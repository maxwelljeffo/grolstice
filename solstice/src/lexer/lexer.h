#ifndef LEXER_H
#define LEXER_H

#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

#include "../include/error.h"
#include "../include/nothing.h"

#include "SolsType.h"
#include "SolsToken.h"
#include "SolsLiteral.h"

// A map containing all corresponding strs and token types.
// Use the getTokenType() function to search this
extern struct _SolsTokenTypeMap {char* str; SolsTokenType type;} SolsTokenTypeMap[];

// Represents the current state of the lexer.
// .input is the Solstice program as written by the user.
// .output is the lexed Solstice program, which is constructed by the lex() function.
// .current represents the current character from .input being lexed. 
typedef struct SolsLexer {
    char* input;
    size_t inputsize;
    SolsTokens output;
    size_t current;
} SolsLexer;

Result(SolsLexer, charptr);

// Creates a lexer for use by the lex() function.
// Returns: 
//    Success: Constructed SolsLexer
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(SolsLexer, charptr) createLexer(char* input);

// Uses the provided lexer to scan the code, and create tokens.
// Returne:
//    Success: Nothing
//    Failure: char* detailing what went wrong (usually user failure or memory failure)
ResultType(Nothing, charptr) lex(SolsLexer* lexer);

Result(char, Nothing);

// Peeks at the next token in the lexer.
// Returns:
//    Success: The token with offset ahead
//    Failure: Nothing (requested character is out of bounds)
ResultType(char, Nothing) lexerPeek(SolsLexer* lexer, size_t ahead);

// Consumes the next token in the lexer.
//    Success: The token that has just been consumed
//    Failure: Nothing (requested character is out of bounds)
ResultType(char, Nothing) lexerConsume(SolsLexer* lexer);

// Helper function to classify tokens
// Returns:
//    Success: A SolsToken which has all information needed from the token.
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(SolsToken, charptr) identifyToken(const char* token);

Result(SolsTokenType, Nothing);

// Helper function to convert a char* into a SolsTokenType using the SolsTokenTypeMap.
// Returns:
//    Success: The corresponding SolsTokenType
//    Failure: Nothing (meaning the token is likely an identifier)
ResultType(SolsTokenType, Nothing) getTokenType(const char* input);

// Helper function to lex type signatures into tokens
// FIXME this function is a work in progress
ResultType(Nothing, charptr) processTypeSignature(SolsLexer* lexer);


#endif
