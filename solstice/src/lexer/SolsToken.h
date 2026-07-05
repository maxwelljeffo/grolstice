#ifndef SOLSTOKEN_H
#define SOLSTOKEN_H

#include <stdarg.h>

#include "../include/error.h"
#include "../include/nothing.h"

#include "SolsType.h"
#include "SolsLiteral.h"

typedef enum SolsTokenType {
    STT_IDENTIFIER, STT_LITERAL, STT_TYPE, STT_DOT,
    STT_OPEN_CURLY, STT_CLOSE_CURLY, STT_OPEN_PAREN, STT_CLOSE_PAREN,
    STT_OP_ADD, STT_OP_SUB, STT_OP_MUL, STT_OP_DIV,
    STT_OP_ADDTO, STT_OP_SUBTO, STT_OP_MULTO, STT_OP_DIVTO,
    STT_OP_INCREMENT, STT_OP_DECREMENT, STT_OP_SET,
    STT_OP_GREATER, STT_OP_LESSER, STT_OP_EQUAL, STT_OP_INEQUAL, STT_OP_EQGREATER, STT_OP_EQLESSER,
    STT_KW_DEF, STT_KW_LAMBDA, STT_KW_RETURN,
    STT_KW_USE, STT_KW_STRUCT, STT_KW_ENUM, STT_KW_CONSTRUCTOR, STT_KW_DESTRUCTOR, STT_KW_DUPLICATOR,
    STT_KW_AS, STT_KW_SIZEOF,
    STT_KW_PRIVATE, STT_KW_PROTECTED,
    STT_KW_PUTS, STT_KW_IF, STT_KW_ELSE, STT_KW_WHILE, STT_KW_BREAK, STT_KW_CONTINUE,
    STT_KW_NEW, STT_KW_GROUND, STT_LINE_END, STT_COMMA,
    STT_OPEN_SQUARE, STT_CLOSE_SQUARE,
    STT_KW_PRAGMA,
} SolsTokenType;

typedef char* charptr;

// Stores information about the line that the token/node is on, for printing if an error
// occurs.
// .num is the line number, .content is the line's contents.
typedef struct LineInfo {
    size_t num;
    char* content;
} LineInfo;

// Represents a token lexed by the lex() function.
// Most token types exclusively use the .type field, however some tokens require storing
// more data, inside the .as union.
// Those tokens are:
//    STT_LITERAL: A literal value. Uses field .as.literal
//    STT_TYPE: A type descriptor. Uses field .as.type
//    STT_IDENTIFIER: An identifier. Uses field .as.idName
//    STT_KW_GROUND: Ground code embedded inside Solstice. Uses field .as.inlineGround
typedef struct SolsToken {
    SolsTokenType type;
    union {
        SolsLiteral literal;
        SolsType type;
        char* idName;
        char* inlineGround;
    } as;
    LineInfo line;
} SolsToken;

Result(SolsToken, charptr);

// Creates a SolsToken. If the type passed in is STT_LITERAL, STT_TYPE, STT_IDENTIFIER or
// STT_KW_GROUND, the function expects another argument, corresponding to the data type
// the token holds. See the SolsToken struct for more information.
// Returns:
//    Success: The created SolsToken
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(SolsToken, charptr) createSolsToken(SolsTokenType type, ...);

// Frees a SolsToken, specifically the .as field elements.
void freeSolsToken(SolsToken* token);

// Represents a Solstice program, seperated into tokens.
// .at is a pointer to the tokens
// .count is how many tokens are currently being stored
// .capacity is how many tokens worth of memory is allocated
typedef struct SolsTokens {
    SolsToken* at;
    size_t count;
    size_t capacity;
} SolsTokens;

Result(SolsTokens, charptr);

// Creates a SolsTokens holder.
// Returns:
//    Success: Constructed SolsTokens
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(SolsTokens, charptr) createSolsTokens();

// Adds a token to SolsTokens. Used by the lex() function.
// Returns:
//    Success: Nothing
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(Nothing, charptr) addTokenToSolsTokens(SolsTokens* tokens, SolsToken token);


#endif
