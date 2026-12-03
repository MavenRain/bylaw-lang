/* Tokens of the DSL. SHARED by the tcc kits. */
#ifndef LANG_FRONT_LEXER_H
#define LANG_FRONT_LEXER_H

#include "front/base.h"
#include "front/u256.h"

typedef enum {
  TOK_EOF,
  TOK_IDENT,
  TOK_NAT,
  TOK_WORD, /* a U256 or Addr literal; nat is WORD_U256 or WORD_ADDR */
  TOK_LPAREN,
  TOK_RPAREN,
  TOK_COLON,
  TOK_DEFINE,   /* := */
  TOK_ARROW,    /* -> */
  TOK_FATARROW, /* => */
  TOK_STAR,
  TOK_BAR,
  TOK_KW_DEF,
  TOK_KW_REC,
  TOK_KW_FUN,
  TOK_KW_FAMILY,
  TOK_KW_AXIOM,
  TOK_KW_TYPE,
  TOK_KW_SIGMA,
  TOK_KW_STATE,
  TOK_KW_EVENT,
  TOK_KW_RULES,  /* the rules form (restrict-lang S4): a kit form */
  TOK_BYTES,     /* 0x and 66 or 130 hex digits (S5 U3) */
  TOK_KW_CONSTITUTION,
  TOK_KW_AMENDMENT
} TokKind;

typedef struct {
  TokKind kind;
  const char *text;
  size_t len;
  uint64_t nat;
  U256 word; /* WORD: the limbs */
  int line;
  int col;
} Token;

/* The last token is TOK_EOF. */
typedef struct {
  const Token *items;
  size_t count;
} TokenList;

/* SOURCE names the input in diagnostics. Names may contain dot-separated
   identifier components. Returns 1, or 0 after a diagnostic. */
int lex_source(Arena *arena, const char *source, const char *text, size_t len, TokenList *out, Diag *diag);
/* As lex_source, and `.` is also an initial name character (S4): the text
   of the declarations that the checker generates for a cofamily or rules. */
int lex_internal(Arena *arena, const char *source, const char *text, size_t len, TokenList *out, Diag *diag);
const char *tok_kind_name(TokKind kind);

#endif
