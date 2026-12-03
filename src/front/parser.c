/* Grammar:
     decl    := 'def' 'rec'? NAME ':' term ':=' term
              | 'axiom' NAME ':' term
              | 'family' NAME group* ':=' ctor ('|' ctor)*
     ctor    := NAME group*
     group   := '(' NAME+ ':' term ')'
     term    := 'fun' (NAME | group)+ '=>' term
              | group ('->' | '*') term
              | app ('->' term)?
     app     := atom atom*
     atom    := NAME | NAT | 'Type' NAT | 'Sigma' group atom | '(' term ')' */
#include <string.h>

#include "front/parser.h"

#define PARSE_MAX_DEPTH 1000

typedef struct {
  const Token *toks;
  size_t count;
  size_t pos;
  Arena *arena;
  Diag *diag;
  const char *source;
  const char *def;
  Origin origin;
  int depth;
} Parser;

/* One binder group: `(x y : A)` gives two names that share one type. */
typedef struct {
  const char **names;
  size_t count;
  const Term *type;
  const Token *tok;
} Binders;

static const Term *parse_term(Parser *p);
static const Term *parse_atom(Parser *p);

static const Token *peek_at(const Parser *p, size_t ahead) {
  size_t i = p->pos + ahead;
  return &p->toks[i < p->count ? i : p->count - 1];
}

static const Token *cur(const Parser *p) {
  return peek_at(p, 0);
}

static int at(const Parser *p, TokKind kind) {
  return cur(p)->kind == kind;
}

static void bump(Parser *p) {
  p->pos += p->pos + 1 < p->count ? 1u : 0u;
}

static int eat(Parser *p, TokKind kind) {
  if (!at(p, kind)) return 0;
  bump(p);
  return 1;
}

static int oom(Parser *p) {
  return diag_fail(p->diag, "OOM", p->def, "%s: the arena limit is reached", p->source);
}

static int fail_at(Parser *p, const Token *tok, const char *what) {
  return diag_fail(p->diag, "PARSE_EXPECT", p->def, "%s:%d:%d: expected %s, found %s",
                   p->source, tok->line, tok->col, what, tok_kind_name(tok->kind));
}

static int expect(Parser *p, TokKind kind, const char *what) {
  return eat(p, kind) ? 1 : fail_at(p, cur(p), what);
}

static int enter(Parser *p) {
  p->depth++;
  if (p->depth <= PARSE_MAX_DEPTH) return 1;
  return diag_fail(p->diag, "PARSE_DEPTH", p->def, "%s:%d:%d: terms nest deeper than %d levels",
                   p->source, cur(p)->line, cur(p)->col, PARSE_MAX_DEPTH);
}

static const char *token_text(Parser *p, const Token *tok) {
  char *text = arena_strndup(p->arena, tok->text, tok->len);
  if (text == NULL) oom(p);
  return text;
}

static const char *take_name(Parser *p, const char *what) {
  if (!at(p, TOK_IDENT)) {
    fail_at(p, cur(p), what);
    return NULL;
  }
  const Token *tok = cur(p);
  bump(p);
  return token_text(p, tok);
}

static Term *make_term(Parser *p, TermKind kind, int line, int col) {
  Term *term = arena_alloc(p->arena, sizeof *term);
  if (term == NULL) {
    oom(p);
    return NULL;
  }
  term->kind = kind;
  term->line = line;
  term->col = col;
  return term;
}

/* Grows an arena array by doubling. The old block stays in the arena. */
static void *grow(Parser *p, void *items, size_t count, size_t *cap, size_t size) {
  if (count < *cap) return items;
  size_t next = *cap == 0 ? 4 : *cap * 2;
  void *fresh = arena_alloc(p->arena, next * size);
  if (fresh == NULL) {
    oom(p);
    return NULL;
  }
  if (count > 0) memcpy(fresh, items, count * size);
  *cap = next;
  return fresh;
}

static int starts_atom(TokKind kind) {
  switch (kind) {
    case TOK_IDENT:
    case TOK_NAT:
    case TOK_WORD:
    case TOK_LPAREN:
    case TOK_KW_TYPE:
    case TOK_KW_SIGMA:
      return 1;
    case TOK_EOF:
    case TOK_RPAREN:
    case TOK_COLON:
    case TOK_DEFINE:
    case TOK_ARROW:
    case TOK_FATARROW:
    case TOK_STAR:
    case TOK_BAR:
    case TOK_KW_DEF:
    case TOK_KW_REC:
    case TOK_KW_FUN:
    case TOK_KW_FAMILY:
    case TOK_KW_AXIOM:
    case TOK_KW_STATE:
    case TOK_KW_EVENT:
    case TOK_KW_RULES:
    case TOK_BYTES:
    case TOK_KW_CONSTITUTION:
    case TOK_KW_AMENDMENT:
      return 0;
  }
  return 0;
}

/* `(` NAME+ `:` starts a binder group. `(f x)` does not. */
static int at_binder_group(const Parser *p) {
  if (!at(p, TOK_LPAREN) || peek_at(p, 1)->kind != TOK_IDENT) return 0;
  size_t ahead = 2;
  while (peek_at(p, ahead)->kind == TOK_IDENT) ahead++;
  return peek_at(p, ahead)->kind == TOK_COLON;
}

static int parse_group(Parser *p, Binders *out) {
  out->tok = cur(p);
  if (!expect(p, TOK_LPAREN, "'('")) return 0;
  size_t start = p->pos;
  while (at(p, TOK_IDENT)) bump(p);
  out->count = p->pos - start;
  if (out->count == 0) return fail_at(p, cur(p), "a binder name");
  out->names = arena_alloc(p->arena, out->count * sizeof *out->names);
  if (out->names == NULL) return oom(p);
  for (size_t i = 0; i < out->count; i++) {
    out->names[i] = token_text(p, &p->toks[start + i]);
    if (out->names[i] == NULL) return 0;
  }
  if (!expect(p, TOK_COLON, "':'")) return 0;
  out->type = parse_term(p);
  return out->type != NULL && expect(p, TOK_RPAREN, "')'");
}

/* A bare lambda binder `x` has no type. The checker infers it. */
static int parse_bare(Parser *p, Binders *out) {
  out->tok = cur(p);
  out->names = arena_alloc(p->arena, sizeof *out->names);
  if (out->names == NULL) return oom(p);
  out->names[0] = take_name(p, "a binder");
  out->count = 1;
  out->type = NULL;
  return out->names[0] != NULL;
}

/* Builds the nested binders of B around BODY, the last name innermost. */
static const Term *wrap(Parser *p, TermKind kind, const Binders *b, const Term *body) {
  const Term *acc = body;
  for (size_t i = b->count; i > 0 && acc != NULL; i--) {
    Term *node = make_term(p, kind, b->tok->line, b->tok->col);
    if (node == NULL) return NULL;
    node->name = b->names[i - 1];
    node->left = b->type;
    node->right = acc;
    acc = node;
  }
  return acc;
}

static const Term *parse_lambda_tail(Parser *p) {
  if (eat(p, TOK_FATARROW)) return parse_term(p);
  Binders b;
  int ok = at(p, TOK_IDENT) ? parse_bare(p, &b) : parse_group(p, &b);
  if (!ok || !enter(p)) return NULL;
  const Term *body = parse_lambda_tail(p);
  p->depth--;
  return body == NULL ? NULL : wrap(p, TERM_LAM, &b, body);
}

static const Term *parse_fun(Parser *p) {
  bump(p);
  if (at(p, TOK_FATARROW)) {
    fail_at(p, cur(p), "a binder after 'fun'");
    return NULL;
  }
  return parse_lambda_tail(p);
}

static const Term *parse_binder_type(Parser *p) {
  Binders b;
  if (!parse_group(p, &b)) return NULL;
  int sigma = at(p, TOK_STAR);
  if (!sigma && !at(p, TOK_ARROW)) {
    fail_at(p, cur(p), "'->' or '*' after a binder");
    return NULL;
  }
  bump(p);
  const Term *body = parse_term(p);
  return body == NULL ? NULL : wrap(p, sigma ? TERM_SIGMA : TERM_PI, &b, body);
}

static const Term *parse_universe(Parser *p) {
  const Token *tok = cur(p);
  bump(p);
  if (!at(p, TOK_NAT)) {
    fail_at(p, cur(p), "a universe level after 'Type'");
    return NULL;
  }
  Term *term = make_term(p, TERM_UNIV, tok->line, tok->col);
  if (term == NULL) return NULL;
  term->nat = cur(p)->nat;
  bump(p);
  return term;
}

static const Term *parse_sigma_tail(Parser *p) {
  if (!at_binder_group(p)) {
    fail_at(p, cur(p), "a binder (x : A) after 'Sigma'");
    return NULL;
  }
  Binders b;
  if (!parse_group(p, &b)) return NULL;
  const Term *body = parse_atom(p);
  return body == NULL ? NULL : wrap(p, TERM_SIGMA, &b, body);
}

/* `Sigma (x : A) Sigma (y : B) C` nests without parentheses, so it counts
   toward the depth limit. */
static const Term *parse_sigma(Parser *p) {
  bump(p);
  const Term *term = enter(p) ? parse_sigma_tail(p) : NULL;
  p->depth--;
  return term;
}

static const Term *parse_paren(Parser *p) {
  bump(p);
  const Term *inner = parse_term(p);
  return inner != NULL && expect(p, TOK_RPAREN, "')'") ? inner : NULL;
}

static const Term *parse_leaf(Parser *p, TermKind kind) {
  const Token *tok = cur(p);
  Term *term = make_term(p, kind, tok->line, tok->col);
  if (term == NULL) return NULL;
  term->nat = tok->nat;
  term->word = kind == TERM_WORD ? &tok->word : NULL;
  term->name = kind == TERM_VAR ? token_text(p, tok) : NULL;
  bump(p);
  return kind == TERM_VAR && term->name == NULL ? NULL : term;
}

static const Term *parse_atom(Parser *p) {
  const Token *tok = cur(p);
  switch (tok->kind) {
    case TOK_IDENT: return parse_leaf(p, TERM_VAR);
    case TOK_NAT: return parse_leaf(p, TERM_NAT);
    case TOK_WORD: return parse_leaf(p, TERM_WORD);
    case TOK_LPAREN: return parse_paren(p);
    case TOK_KW_TYPE: return parse_universe(p);
    case TOK_KW_SIGMA: return parse_sigma(p);
    case TOK_EOF:
    case TOK_RPAREN:
    case TOK_COLON:
    case TOK_DEFINE:
    case TOK_ARROW:
    case TOK_FATARROW:
    case TOK_STAR:
    case TOK_BAR:
    case TOK_KW_DEF:
    case TOK_KW_REC:
    case TOK_KW_FUN:
    case TOK_KW_FAMILY:
    case TOK_KW_AXIOM:
    case TOK_KW_STATE:
    case TOK_KW_EVENT:
    case TOK_KW_RULES:
    case TOK_BYTES:
    case TOK_KW_CONSTITUTION:
    case TOK_KW_AMENDMENT:
      break;
  }
  fail_at(p, tok, "a term");
  return NULL;
}

static const Term *parse_app(Parser *p) {
  const Term *head = parse_atom(p);
  while (head != NULL && starts_atom(cur(p)->kind)) {
    const Term *arg = parse_atom(p);
    Term *app = arg == NULL ? NULL : make_term(p, TERM_APP, head->line, head->col);
    if (app == NULL) return NULL;
    app->left = head;
    app->right = arg;
    head = app;
  }
  return head;
}

static const Term *parse_term_body(Parser *p) {
  if (at(p, TOK_KW_FUN)) return parse_fun(p);
  if (at_binder_group(p)) return parse_binder_type(p);
  const Term *head = parse_app(p);
  if (head == NULL || !at(p, TOK_ARROW)) return head;
  const Token *arrow = cur(p);
  bump(p);
  const Term *body = parse_term(p);
  Term *pi = body == NULL ? NULL : make_term(p, TERM_PI, arrow->line, arrow->col);
  if (pi == NULL) return NULL;
  pi->name = NULL;
  pi->left = head;
  pi->right = body;
  return pi;
}

static const Term *parse_term(Parser *p) {
  const Term *term = enter(p) ? parse_term_body(p) : NULL;
  p->depth--;
  return term;
}

static int parse_fields(Parser *p, const Field **out, size_t *out_count) {
  Field *items = NULL;
  size_t count = 0;
  size_t cap = 0;
  while (at_binder_group(p)) {
    Binders b;
    if (!parse_group(p, &b)) return 0;
    for (size_t i = 0; i < b.count; i++) {
      items = grow(p, items, count, &cap, sizeof *items);
      if (items == NULL) return 0;
      items[count].name = b.names[i];
      items[count].type = b.type;
      items[count].line = b.tok->line;
      items[count].col = b.tok->col;
      count++;
    }
  }
  *out = items;
  *out_count = count;
  return 1;
}

static int parse_def(Parser *p, Decl *d) {
  bump(p);
  d->kind = DECL_DEF;
  d->is_rec = eat(p, TOK_KW_REC);
  d->name = take_name(p, "a definition name");
  if (d->name == NULL) return 0;
  p->def = d->name;
  if (!expect(p, TOK_COLON, "':'")) return 0;
  d->type = parse_term(p);
  if (d->type == NULL || !expect(p, TOK_DEFINE, "':='")) return 0;
  d->body = parse_term(p);
  return d->body != NULL;
}

static int parse_axiom(Parser *p, Decl *d) {
  bump(p);
  d->kind = DECL_AXIOM;
  d->name = take_name(p, "an axiom name");
  if (d->name == NULL) return 0;
  p->def = d->name;
  if (!expect(p, TOK_COLON, "':'")) return 0;
  d->type = parse_term(p);
  return d->type != NULL;
}

static int parse_family(Parser *p, Decl *d) {
  bump(p);
  d->kind = DECL_FAMILY;
  d->name = take_name(p, "a family name");
  if (d->name == NULL) return 0;
  p->def = d->name;
  if (!parse_fields(p, &d->params, &d->param_count) || !expect(p, TOK_DEFINE, "':='")) return 0;
  Ctor *ctors = NULL;
  size_t count = 0;
  size_t cap = 0;
  do {
    ctors = grow(p, ctors, count, &cap, sizeof *ctors);
    if (ctors == NULL) return 0;
    Ctor *ctor = &ctors[count];
    count++;
    ctor->line = cur(p)->line;
    ctor->col = cur(p)->col;
    ctor->name = take_name(p, "a constructor name");
    if (ctor->name == NULL || !parse_fields(p, &ctor->fields, &ctor->field_count)) return 0;
  } while (eat(p, TOK_BAR));
  d->ctors = ctors;
  d->ctor_count = count;
  return 1;
}

/* `event NAME group*` (U3, from restrict-lang K4a1): a family declaration
   with one constructor, the event. The checker adds the constructor to the
   family Out of the domain. */
static int parse_event(Parser *p, Decl *d) {
  size_t cap = 0;
  Ctor *ctor;
  bump(p);
  d->kind = DECL_FAMILY;
  d->type = NULL;
  d->body = NULL;
  d->params = NULL;
  d->param_count = 0;
  d->name = take_name(p, "an event name");
  if (d->name == NULL) return 0;
  p->def = d->name;
  ctor = grow(p, NULL, 0, &cap, sizeof *ctor);
  if (ctor == NULL) return 0;
  ctor->name = d->name;
  ctor->line = d->line;
  ctor->col = d->col;
  d->ctors = ctor;
  d->ctor_count = 1u;
  return parse_fields(p, &ctor->fields, &ctor->field_count);
}

/* `rules R S M T := r1 | ... | rk` (restrict-lang S4, Q-S4-1 (a)): names
   only. The params hold the state type S, the move type M and the transfer
   helper T, with no types. The constructors hold the rule names, with no
   fields. The checker elaborates the form to text. */
static int parse_rules(Parser *p, Decl *d) {
  static const char *const WHAT[] = {"a state type name", "a move type name", "a transfer helper name"};
  Field *names;
  Ctor *ctors = NULL;
  size_t cap = 0;
  size_t count = 0;
  size_t j;
  bump(p);
  d->kind = DECL_RULES;
  d->name = take_name(p, "a rules name");
  if (d->name == NULL) return 0;
  p->def = d->name;
  names = grow(p, NULL, 0, &cap, sizeof *names);
  if (names == NULL) return 0;
  for (j = 0; j < 3u; j++) {
    names[j].line = cur(p)->line;
    names[j].col = cur(p)->col;
    names[j].name = take_name(p, WHAT[j]);
    if (names[j].name == NULL) return 0;
  }
  d->params = names;
  d->param_count = 3u;
  if (!expect(p, TOK_DEFINE, "':='")) return 0;
  cap = 0;
  do {
    ctors = grow(p, ctors, count, &cap, sizeof *ctors);
    if (ctors == NULL) return 0;
    ctors[count].line = cur(p)->line;
    ctors[count].col = cur(p)->col;
    ctors[count].name = take_name(p, "a rule name");
    if (ctors[count].name == NULL) return 0;
    count++;
  } while (eat(p, TOK_BAR));
  d->ctors = ctors;
  d->ctor_count = count;
  return 1;
}

static int gov_hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int gov_decode_bytes(Parser *p, size_t want_len, unsigned char *out, const char *what) {
  const Token *tok = cur(p);
  if (tok->kind != TOK_BYTES || tok->nat != want_len) return fail_at(p, tok, what);
  for (size_t i = 0; i < want_len; i++) {
    int hi = gov_hex_val(tok->text[2u + 2u * i]);
    int lo = gov_hex_val(tok->text[2u + 2u * i + 1u]);
    if (hi < 0 || lo < 0) return fail_at(p, tok, what);
    out[i] = (unsigned char)(hi * 16 + lo);
  }
  bump(p);
  return 1;
}

static int gov_field(Parser *p, const char *name, const char *what) {
  const Token *tok = cur(p);
  size_t nlen = strlen(name);
  if (tok->kind != TOK_IDENT || tok->len != nlen || memcmp(tok->text, name, nlen) != 0)
    return fail_at(p, tok, what);
  bump(p);
  return 1;
}

static int gov_nat(Parser *p, uint64_t *out) {
  const Token *tok = cur(p);
  if (tok->kind != TOK_NAT) return fail_at(p, tok, "a Nat literal");
  *out = tok->nat;
  bump(p);
  return 1;
}

static int parse_gov(Parser *p, GovLink *g, int genesis) {
  const Token *tok = cur(p);
  p->def = NULL;
  memset(g, 0, sizeof *g);
  g->is_genesis = genesis;
  g->line = tok->line;
  g->col = tok->col;
  bump(p);
  if (genesis) {
    if (!gov_field(p, "rulesets", "'rulesets'") || !gov_nat(p, &g->rulesets)) return 0;
  }
  if (!gov_field(p, "epoch", "'epoch'") || !gov_nat(p, &g->epoch)) return 0;
  if (!gov_field(p, "threshold", "'threshold'") || !gov_nat(p, &g->t)) return 0;
  if (!gov_field(p, "ruleset", "'ruleset'") || !gov_nat(p, &g->ruleset)) return 0;
  if (!gov_field(p, "params", "'params'")) return 0;
  size_t pc = 0;
  while (peek_at(p, pc)->kind == TOK_WORD) pc++;
  if (pc > 0u) {
    U256 *ps = arena_alloc(p->arena, pc * sizeof *ps);
    uint64_t *ss = arena_alloc(p->arena, pc * sizeof *ss);
    if (ps == NULL || ss == NULL) return oom(p);
    for (size_t i = 0; i < pc; i++) {
      ps[i] = cur(p)->word;
      ss[i] = cur(p)->nat;
      bump(p);
    }
    g->params = ps;
    g->param_sorts = ss;
    g->param_count = pc;
  }
  if (!gov_field(p, "group", "'group'") ||
      !gov_decode_bytes(p, 33u, g->group, "a 33-byte compressed public key"))
    return 0;
  if (!gov_field(p, "members", "'members'")) return 0;
  size_t mc = 0;
  while (peek_at(p, mc)->kind == TOK_BYTES && peek_at(p, mc)->nat == 33u) mc++;
  if (mc == 0u) return fail_at(p, cur(p), "a 33-byte compressed public key");
  unsigned char *mems = arena_alloc(p->arena, mc * 33u);
  if (mems == NULL) return oom(p);
  for (size_t i = 0; i < mc; i++) {
    if (!gov_decode_bytes(p, 33u, mems + i * 33u, "a 33-byte compressed public key")) return 0;
  }
  g->members = mems;
  g->n = mc;
  if (!genesis) {
    if (!gov_field(p, "signature", "'signature'") ||
        !gov_decode_bytes(p, 65u, g->sig, "a 65-byte FROST signature"))
      return 0;
  }
  return 1;
}

static int parse_decl(Parser *p, Decl *d) {
  const Token *tok = cur(p);
  p->def = NULL;
  d->origin = p->origin;
  d->line = tok->line;
  d->col = tok->col;
  d->is_state = tok->kind == TOK_KW_STATE;
  d->is_event = tok->kind == TOK_KW_EVENT;
  d->is_rec = 0; /* S2 U6 R3: the arena is not zeroed */
  switch (tok->kind) {
    case TOK_KW_DEF: return parse_def(p, d);
    case TOK_KW_AXIOM: return parse_axiom(p, d);
    case TOK_KW_FAMILY: return parse_family(p, d);
    case TOK_KW_STATE: return parse_family(p, d);
    case TOK_KW_EVENT: return parse_event(p, d);
    case TOK_KW_RULES: return parse_rules(p, d);
    case TOK_EOF:
    case TOK_IDENT:
    case TOK_NAT:
    case TOK_WORD:
    case TOK_LPAREN:
    case TOK_RPAREN:
    case TOK_COLON:
    case TOK_DEFINE:
    case TOK_ARROW:
    case TOK_FATARROW:
    case TOK_STAR:
    case TOK_BAR:
    case TOK_KW_REC:
    case TOK_KW_FUN:
    case TOK_KW_TYPE:
    case TOK_KW_SIGMA:
    case TOK_BYTES:
    case TOK_KW_CONSTITUTION:
    case TOK_KW_AMENDMENT:
      break;
  }
  return fail_at(p, tok, "'def', 'axiom', 'family', 'state', 'event', 'rules', 'constitution' or 'amendment'");
}

int parse_source(Arena *arena, const char *source, Origin origin, const TokenList *toks, DeclList *list, Diag *diag) {
  Parser p = {
    .toks = toks->items, .count = toks->count, .pos = 0, .arena = arena, .diag = diag,
    .source = source, .def = NULL, .origin = origin, .depth = 0,
  };
  Decl *items = list->items;
  size_t count = list->count;
  size_t cap = list->cap;
  GovLink *gov = list->gov;
  size_t gov_count = list->gov_count;
  size_t gov_cap = list->gov_cap;
  while (!at(&p, TOK_EOF)) {
    if (at(&p, TOK_KW_CONSTITUTION) || at(&p, TOK_KW_AMENDMENT)) {
      int genesis = at(&p, TOK_KW_CONSTITUTION);
      gov = grow(&p, gov, gov_count, &gov_cap, sizeof *gov);
      if (gov == NULL || !parse_gov(&p, &gov[gov_count], genesis)) return 0;
      gov_count++;
      continue;
    }
    items = grow(&p, items, count, &cap, sizeof *items);
    if (items == NULL || !parse_decl(&p, &items[count])) return 0;
    count++;
  }
  list->items = items;
  list->count = count;
  list->cap = cap;
  list->gov = gov;
  list->gov_count = gov_count;
  list->gov_cap = gov_cap;
  return 1;
}
