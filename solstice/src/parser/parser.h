#ifndef PARSER_H
#define PARSER_H

#include "SolsNode.h"
#include "../lexer/SolsToken.h"
#include "../include/error.h"
#include "../include/nothing.h"

// Defines precedence for different tokens.
// Lower number means higher priority.
// Any operation involving same or higher precedence than
// the current token's precedence should be processed first
// (i.e. placed further down the tree) 
typedef enum SolsTokenPrecedence {
    STP_NEWLINE = 0,
    STP_PUTS = 1,
    STP_IF = 1,
    STP_WHILE = 1,
    STP_COMPARE = 2,
    STP_SET = 3,
    STP_FUNCTION = 4,
    STP_ADD = 5,
    STP_MUL = 6,
    STP_OTHER = 7,
} SolsTokenPrecedence;

// Gets the precedence of the provided token.
SolsTokenPrecedence getPrecedence(SolsToken* token);

// Holds information about the parser.
// .input is lexed tokens, produced by a lexer.
// .current is the token currently being parsed.
// .output is the final product of the parser.
// .currentParent points to the current node being processed
// .errors holds any errors generated during parsing
typedef struct SolsParser {
    SolsTokens* input;
    size_t current;
    SolsNode output;
    SolsNode* currentParent;
    struct {
        size_t count;
        size_t capacity;
        char** at;
    } errors;
} SolsParser;

Result(SolsParser, charptr);

// Creates a SolsParser.
// Returns:
//    Success: Constructed SolsParser
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(SolsParser, charptr) createSolsParser(SolsTokens* input);

// Parses the tokens in the SolsParser into an AST.
// Returns:
//    Success: Nothing (output is stored in the passed SolsLexer)
//    Failure: char* detailing what went wrong (usually user error)
ResultType(Nothing, charptr) parse(SolsParser* parser);

Result(SolsNode, Nothing);

// Parses one singular node and returns it. 
// Returns:
//    Success: The parsed SolsNode
//    Failure: Nothing (out of bounds, or an error)

Result(SolsToken, Nothing);

// Peeks at a token at a specific index in the lexer, 0 being the first token.
// Returns:
//    Success: The requested token
//    Failure: Nothing (token is out of bounds)
ResultType(SolsToken, Nothing) parserLookAt(SolsParser* parser, size_t where);

// Peeks at future tokens in the parser, 0 meaning current token, 1 the next.
// Returns:
//    Success: The requested token
//    Failure: Nothing (token is out of bounds)
ResultType(SolsToken, Nothing) parserPeek(SolsParser* parser, int64_t ahead);

// Consumes the next token in the parser.
// Returns:
//    Success: The requested token
//    Failure: Nothing (we have reached the end of the tokens passed)
ResultType(SolsToken, Nothing) parserConsume(SolsParser* parser);

// Macro for cleaner handling of each token type in the parser.
// Calls functions and returns errors for you! Such amazing
#define PARSER_HANDLE(tokentype) {\
    ResultType(Nothing, charptr) __result = parse##tokentype(parser);\
    if (__result.error) {\
        createParserError(parser, __result.as.error);\
    }\
    break;\
}

#endif
