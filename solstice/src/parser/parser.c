#include "parser.h"
#include "SolsNode.h"

#include "../include/estr.h"
#include "../include/ansii.h"
#include "../interactive/interactive.h"
#include <groundvm.h>
#include <string.h>

char* parseEscapeSequences(const char* in) {
    size_t len = strlen(in);
    size_t currentPos = 0;
                                                                                                                                                                   
    char* ret = malloc(len + 1);
    if (ret == NULL) {
        return NULL;
    }

    for (size_t i = 0; i < len; i++) {
        if (in[i] == '\\') {
            if (i + 1 >= len) {
                ret[currentPos++] = '\\';
            } else {
                switch (in[i+1]) {
                    case '\\':
                        ret[currentPos++] = '\\';
                        i++;
                        break;
                    case 'n':
                        ret[currentPos++] = '\n';
                        i++;
                        break;
                    case 't':
                        ret[currentPos++] = '\t';
                        i++;
                        break;
                    case 'r':
                        ret[currentPos++] = '\r';
                        i++;
                        break;
                    case '"':
                        ret[currentPos++] = '"';
                        i++;
                        break;
                    case '\'':
                        ret[currentPos++] = '\'';
                        i++;
                        break;
                    case 'a':
                        ret[currentPos++] = '\a';
                        i++;
                        break;
                    case 'b':
                        ret[currentPos++] = '\b';
                        i++;
                        break;
                    case 'f':
                        ret[currentPos++] = '\f';
                        i++;
                        break;
                    case 'v':
                        ret[currentPos++] = '\v';
                        i++;
                        break;
                    case 'e':
                    case 'E':
                        ret[currentPos++] = '\x1b';
                        i++;
                        break;
                    case 'x':
                    case 'X': {
                        i++; // consume 'x' or 'X'
                        unsigned int val = 0;
                        int count = 0;
                        while (count < 2 && i + 1 < len) {
                            char c = in[i+1];
                            if (c >= '0' && c <= '9') {
                                val = val * 16 + (c - '0');
                            } else if (c >= 'a' && c <= 'f') {
                                val = val * 16 + (c - 'a' + 10);
                            } else if (c >= 'A' && c <= 'F') {
                                val = val * 16 + (c - 'A' + 10);
                            } else {
                                break;
                            }
                            i++;
                            count++;
                        }
                        if (count > 0) {
                            ret[currentPos++] = (char)val;
                        } else {
                            // No hex digits, treat as literal '\' and 'x' or 'X'
                            ret[currentPos++] = '\\';
                            ret[currentPos++] = in[i]; // which is 'x' or 'X'
                        }
                        break;
                    }
                    case '0':
                    case '1':
                    case '2':
                    case '3':
                    case '4':
                    case '5':
                    case '6':
                    case '7': {
                        unsigned int val = in[i+1] - '0';
                        int count = 1;
                        i++; // consume first octal digit
                        while (count < 3 && i + 1 < len) {
                            char c = in[i+1];
                            if (c >= '0' && c <= '7') {
                                val = val * 8 + (c - '0');
                                i++;
                                count++;
                            } else {
                                break;
                            }
                        }
                        ret[currentPos++] = (char)val;
                        break;
                    }
                    default:
                        ret[currentPos++] = '\\';
                        ret[currentPos++] = in[i+1];
                        i++;
                        break;
                }
            }
        } else {
            ret[currentPos++] = in[i];
        }
    }

    ret[currentPos] = '\0';
    return ret;
}

SolsTokenPrecedence getPrecedence(SolsToken *token) {
    static size_t braceCount = 0;
    static size_t squareBracketCount = 0;
    switch (token->type) {
        case STT_OPEN_CURLY: {
            braceCount++;
            return STP_OTHER;
        }
        case STT_CLOSE_CURLY: {
            braceCount--;
            return STP_OTHER;
        }
        case STT_OPEN_SQUARE: {
            squareBracketCount++;
            return STP_OTHER;
        }
        case STT_CLOSE_SQUARE: {
            squareBracketCount--;
            return STP_OTHER;
        }
        default: break;
    }
    if (braceCount > 0) {
        return STP_OTHER;
    }
    if (squareBracketCount > 0) {
        return STP_OTHER;
    }
    switch (token->type) {
        case STT_LINE_END: return STP_NEWLINE;
        case STT_KW_PUTS: return STP_PUTS;
        case STT_KW_IF: return STP_IF;
        case STT_KW_WHILE: return STP_WHILE;
        case STT_OP_ADDTO:
        case STT_OP_SUBTO:
        case STT_OP_MULTO:
        case STT_OP_DIVTO:
        case STT_OP_INCREMENT:
        case STT_OP_DECREMENT:
        case STT_OP_SET: return STP_SET;
        // FIXME figure out how to do functions
        case STT_OP_MUL: case STT_OP_DIV: return STP_MUL;
        case STT_OP_ADD: case STT_OP_SUB: return STP_ADD;
        case STT_OP_EQUAL:
        case STT_OP_EQGREATER:
        case STT_OP_EQLESSER:
        case STT_OP_INEQUAL:
        case STT_OP_GREATER:
        case STT_OP_LESSER: return STP_COMPARE;
        default: return STP_OTHER;
    }
}

ResultType(SolsParser, charptr) createSolsParser(SolsTokens* input) {
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_ROOT);
    if (node.error) {
        Estr str = CREATE_ESTR(node.as.error);
        APPEND_ESTR(str, " (in createSolsParser() function)");
        return Error(SolsParser, charptr, str.str);
    }
    SolsParser parser = {
        .input = input,
        .current = 0,
        .output = node.as.success,
        .errors.capacity = 32,
        .errors.count = 0,
        .errors.at = malloc(sizeof(char*) * 32)
    };
    if (parser.errors.at == NULL) {
        return Error(SolsParser, charptr, "Couldn't allocate memory to store errors (in createSolsParser() function)");
    }
    return Success(SolsParser, charptr, parser);
}

void addToParserErrors(SolsParser* parser, char* errors) {
    if (parser->errors.count + 1 >= parser->errors.capacity) {
        parser->errors.capacity *= 2;
        char** tmp = realloc(parser->errors.at, sizeof(char*) * parser->errors.capacity);
        if (tmp == NULL) {
            parser->errors.at[parser->errors.count - 1] = "Failed to allocate more memory for addToParserErrors function";
            return;
        }
        parser->errors.at = tmp;
    }
    parser->errors.at[parser->errors.count] = errors;
    parser->errors.count++;
}

void createParserError(SolsParser* parser, char* what) {

    ResultType(SolsToken, Nothing) prevToken = Error(SolsToken, Nothing, {});
    SolsToken token = parserPeek(parser, 0).as.success;
    ResultType(SolsToken, Nothing) nextToken = Error(SolsToken, Nothing, {});

    // Find tokens for previous line
    if (parser->current > 1) {
        for (size_t i = parser->current - 1; i > 0; i--) {
            ResultType(SolsToken, Nothing) check = parserLookAt(parser, i - 1);
            if (check.error) break;
            if (check.as.success.line.num != token.line.num) {
                prevToken = check;
                break;
            }
        }
    }

    // Find tokens for next line
    for (size_t i = parser->current; i < parser->input->count; i++) {
        ResultType(SolsToken, Nothing) check = parserLookAt(parser, i);
        if (check.error) break;
        if (check.as.success.line.num != token.line.num) {
            nextToken = check;
            break;
        }
    }

    if (parser->errors.count + 1 >= parser->errors.capacity) {
        parser->errors.capacity *= 2;
        char** tmp = realloc(parser->errors.at, sizeof(char*) * parser->errors.capacity);
        if (tmp == NULL) {
            parser->errors.at[parser->errors.count - 1] = "Failed to allocate more memory for createParserError function";
            return;
        }
        parser->errors.at = tmp;
    }
    Estr err = CREATE_ESTR(ESC_BOLD ESC_RED_FG "error: " ESC_RESET ESC_BOLD);

    // Append the main error message and a newline
    APPEND_ESTR(err, what);
    APPEND_ESTR(err, "\n" ESC_RESET);

    APPEND_ESTR(err, ESC_CYAN_FG "-> " ESC_RESET);
    APPEND_ESTR(err, "on line ");

    // Format the line number
    char line_buf[16];
    snprintf(line_buf, sizeof(line_buf), "%zu", token.line.num);
    APPEND_ESTR(err, line_buf);

    APPEND_ESTR(err, "\n\n");
    // Append line before
    if (!prevToken.error) {
        if (prevToken.as.success.line.content != NULL) {
            APPEND_ESTR(err, prevToken.as.success.line.content);
            APPEND_ESTR(err, "\n");
        }
    }
    // Append the actual content of the line that failed
    APPEND_ESTR(err, token.line.content);
    APPEND_ESTR(err, "\n");
    if (!nextToken.error) {
        APPEND_ESTR(err, nextToken.as.success.line.content);
        APPEND_ESTR(err, "\n");
    }

    // Output the final constructed error
    parser->errors.at[parser->errors.count] = err.str;
    parser->errors.count++;
}

// Parses a type, inclusive of generic arguments.
// Will always return a SolsNode with type SNT_TYPE, with the type in .as.type
static ResultType(SolsNode, charptr) parseType(SolsParser* parser);
static ResultType(SolsNode, charptr) parseType(SolsParser* parser) {
    // get next token
    ResultType(SolsToken, Nothing) next = parserConsume(parser);
    if (next.error) {
        return Error(SolsNode, charptr, "Expecting token");
    }
    char* idType = NULL;
    bool bracketConsumed = false;
    switch (next.as.success.type) {
        case STT_TYPE: {
            return createSolsNode(SNT_TYPE, next.as.success.as.type);
        }
        case STT_IDENTIFIER: {
            idType = next.as.success.as.idName;
            break;
        }
        case STT_OPEN_SQUARE: {
            if (parser->current < 2) {
                return Error(SolsNode, charptr, "wowowowowow you got the legendary error wowowow max couldn't be bothered to fix it properly so this is why you're getting the error lmao");
            }
            SolsToken node = parser->input->at[parser->current - 2];
            idType = node.as.idName;
            bracketConsumed = true;
            break;
        }
        default: {
            return Error(SolsNode, charptr, "Expecting type identifier");
        }
    }

    SolsType type = ({
        ResultType(SolsType, charptr) _res = createIdentifiedSolsType(idType);
        if (_res.error) {
            return Error(SolsNode, charptr, _res.as.error);
        }
        _res.as.success;
    });

    if (!bracketConsumed) {
        next = parserPeek(parser, 1);
        if (next.error || next.as.success.type != STT_OPEN_SQUARE) {
            return createSolsNode(SNT_TYPE, type);
        }
        parserConsume(parser); // opening square bracket
    }

    type.type = STT_GENERIC;

    for (;;) {
        ResultType(SolsNode, charptr) childType = parseType(parser);
        if (childType.error) return childType;

        addGenericFieldToType(&type, childType.as.success.as.type);

        next = parserConsume(parser);
        if (next.error) {
            return Error(SolsNode, charptr, "Expecting ']' to end generic argument list");
        }

        if (next.as.success.type == STT_CLOSE_SQUARE) {
            break;
        }

        if (next.as.success.type != STT_COMMA) {
            return Error(SolsNode, charptr, "Expecting ',' or ']' after generic argument");
        }
    }

    return createSolsNode(SNT_TYPE, type);
}

static inline ResultType(Nothing, charptr) parseIdentifier(SolsParser* parser) {
    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) {
        return Error(Nothing, charptr, "ruh roh");
    }
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_IDENTIFIER, peek.as.success.as.idName);
    if (node.error) {
        Estr err = CREATE_ESTR(node.as.error);
        APPEND_ESTR(err, " (in parseLiteral() function)");
        return Error(Nothing, charptr, err.str);
    }
    node.as.success.line = peek.as.success.line;
    node.as.success.accessArg = (GroundArg) {
        .type = VALREF,
        .value.refName = peek.as.success.as.idName
    };
    addChildToSolsNode(parser->currentParent, node.as.success);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseSet(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting identifier before '='");
    }
    if (parser->currentParent->children.at[parser->output.children.count - 1].type != SNT_IDENTIFIER &&
        parser->currentParent->children.at[parser->output.children.count - 1].type != SNT_DOT) {
        return Error(Nothing, charptr, "Expecting identifier before '='");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the identifier (previous node)
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    size_t bracketCount = 0;
    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;

        if (peek.as.success.type == STT_OPEN_CURLY) bracketCount++;
        else if (peek.as.success.type == STT_CLOSE_CURLY && bracketCount > 0) bracketCount--;

        if (bracketCount == 0 && getPrecedence(&peek.as.success) <= STP_SET) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_SET);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '='");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the set node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseAdd(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '+'");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_ADD) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_ADD);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '+'");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the set node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseSub(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '-'");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_ADD) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_SUB);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '-'");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the set node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseMul(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '*'");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_MUL) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_MUL);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '*'");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the set node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseDiv(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '/'");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_MUL) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_DIV);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '/'");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the set node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseEqual(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '=='");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_EQUAL);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '=='");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the equal node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseInequal(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '!='");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_INEQUAL);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '!='");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the equal node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseGreater(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '>'");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_GREATER);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '>'");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the equal node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseLesser(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '<'");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_LESSER);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '<'");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the equal node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseEqGreater(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '>='");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_EQGREATER);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '>='");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the equal node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseEqLesser(SolsParser* parser) {
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting something before '<='");
    }

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    // Get the previous node
    SolsNode idNode = parser->currentParent->children.at[parser->currentParent->children.count - 1];

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_OP_EQLESSER);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after '<='");
    }

    // Copy idnode into set node
    addChildToSolsNode(&node.as.success, idNode);

    // Copy nodes into the set node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    // Put the equal node where the idNode was
    parser->currentParent->children.count--;
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseLiteral(SolsParser* parser) {
    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) {
        return Error(Nothing, charptr, "ruh roh");
    }
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_LITERAL, peek.as.success.as.literal);
    if (node.error) {
        Estr err = CREATE_ESTR(node.as.error);
        APPEND_ESTR(err, " (in parseLiteral() function)");
        return Error(Nothing, charptr, err.str);
    }
    node.as.success.line = peek.as.success.line;
    GroundValue value;
    switch (peek.as.success.as.literal.type) {
        case SLT_INT: {
            value = groundCreateValue(INT, peek.as.success.as.literal.as.intv);
            break;
        }
        case SLT_DOUBLE: {
            value = groundCreateValue(DOUBLE, peek.as.success.as.literal.as.doublev);
            break;
        }
        case SLT_STRING: {
            value = groundCreateValue(STRING, parseEscapeSequences(peek.as.success.as.literal.as.stringv));
            break;
        }
        case SLT_BOOL: {
            value = groundCreateValue(BOOL, peek.as.success.as.literal.as.boolv);
            break;
        }
        case SLT_CHAR: {
            value = groundCreateValue(CHAR, peek.as.success.as.literal.as.charv);
            break;
        }
    }
    node.as.success.accessArg = (GroundArg) {
        .type = VALUE,
        .value.value = value
    };
    addChildToSolsNode(parser->currentParent, node.as.success);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parsePuts(SolsParser* parser) {

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_PUTS) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_PUTS);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    // Copy nodes into the sols node
    for (size_t i = 0; i < putsParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[i]);
    }

    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseCodeBlock(SolsParser* parser) {

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    size_t bracketCount = 1;
    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) return Error(Nothing, charptr, "Expecting closing curly brace (})");
        if (peek.as.success.type == STT_OPEN_CURLY) {
            bracketCount++;
        }
        if (peek.as.success.type == STT_CLOSE_CURLY) {
            bracketCount--;
            if (bracketCount < 1) {
                parserConsume(parser);
                break;
            }
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_CODE_BLOCK);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) codeBlockParser = createSolsParser(&tokens.as.success);
    if (codeBlockParser.error) {
        return Error(Nothing, charptr, codeBlockParser.as.error);
    }
    codeBlockParser.as.success.currentParent = &codeBlockParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&codeBlockParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    // Copy nodes into the sols node
    for (size_t i = 0; i < codeBlockParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, codeBlockParser.as.success.output.children.at[i]);
    }
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseWhile(SolsParser* parser) {
    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (peek.as.success.type == STT_OPEN_CURLY) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_WHILE);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) whileParser = createSolsParser(&tokens.as.success);
    if (whileParser.error) return Error(Nothing, charptr, whileParser.as.error);
    whileParser.as.success.currentParent = &whileParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&whileParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    // Copy nodes into the sols node
    for (size_t i = 0; i < whileParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, whileParser.as.success.output.children.at[i]);
    }

    addChildToSolsNode(parser->currentParent, node.as.success);

    if(parserPeek(parser, 1).as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace for while loop body");
    }

    parserConsume(parser);

    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if(res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* whileNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(whileNode, codeBlock);


    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseIf(SolsParser* parser) {
    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (peek.as.success.type == STT_OPEN_CURLY) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_IF);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) ifParser = createSolsParser(&tokens.as.success);
    if (ifParser.error) return Error(Nothing, charptr, ifParser.as.error);
    ifParser.as.success.currentParent = &ifParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&ifParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    // Copy nodes into the sols node
    for (size_t i = 0; i < ifParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, ifParser.as.success.output.children.at[i]);
    }

    addChildToSolsNode(parser->currentParent, node.as.success);

    if(parserPeek(parser, 1).as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace for if statement body");
    }

    parserConsume(parser);

    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if(res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* ifNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(ifNode, codeBlock);


    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseElse(SolsParser* parser) {
    ResultType(SolsNode, charptr) elseNode = createSolsNode(SNT_ELSE);
    if (elseNode.error) {
        return Error(Nothing, charptr, elseNode.as.error);
    }

    if (parser->currentParent->children.count <= 0) {
        return Error(Nothing, charptr, "Expecting if statement before else");
    }
    SolsNode* ifNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    if (ifNode->type != SNT_IF) {
        return Error(Nothing, charptr, "Expecting if statement before else");
    }

    ResultType(SolsToken, Nothing) next = parserPeek(parser, 1);
    if (next.error) {
        return Error(Nothing, charptr, "Expecting 'if' or code block after 'else'");
    }

    if (next.as.success.type == STT_KW_IF) {
        parserConsume(parser);
        ResultType(Nothing, charptr) res = parseIf(parser);
        if (res.error) {
            return res;
        }
        addChildToSolsNode(&elseNode.as.success, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
        parser->currentParent->children.count--;
    } else if (next.as.success.type == STT_OPEN_CURLY) {
        parserConsume(parser);
        ResultType(Nothing, charptr) res = parseCodeBlock(parser);
        if (res.error) {
            return res;
        }

        addChildToSolsNode(&elseNode.as.success, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
        parser->currentParent->children.count--;

    } else {
        return Error(Nothing, charptr, "Expecting 'if' or code block after 'else'");
    }

    // Add ourselves to the end of the if node
    addChildToSolsNode(ifNode, elseNode.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseCloseCurly(SolsParser* parser) {
    (void)parser;
    return Error(Nothing, charptr, "Extra closing curly brace");
}

static inline ResultType(Nothing, charptr) parseLambda(SolsParser* parser) {
    ResultType(SolsToken, Nothing) openBracket = parserConsume(parser);
    if (openBracket.error || openBracket.as.success.type != STT_OPEN_PAREN) {
        return Error(Nothing, charptr, "Expecting '(' after 'lambda'");
    }

    ResultType(SolsType, charptr) type = createSolsType(STT_FUN);
    if (type.error) {
        return Error(Nothing, charptr, type.as.error);
    }

    ResultType(SolsNode, charptr) node = createSolsNode(SNT_LAMBDA);
    if (node.error) {
        return Error(Nothing, charptr, node.as.error);
    }

    // Parse type signature
    for (;;) {
        ResultType(SolsToken, Nothing) next = parserPeek(parser, 1);
        if (next.error) {
            return Error(Nothing, charptr, "Expecting ')' at end of lambda argument list");
        }
        if (next.as.success.type == STT_CLOSE_PAREN) {
            parserConsume(parser);
            break;
        }

        if (type.error) {
            return Error(Nothing, charptr, type.as.error);
        }

        // Pattern of type, name, comma
        ResultType(SolsNode, charptr) typeNode = parseType(parser);
        if (typeNode.error) {
            return Error(Nothing, charptr, typeNode.as.error);
        }

        char* argName;
        next = parserPeek(parser, 1);

        if (next.as.success.type == STT_IDENTIFIER) {
            argName = next.as.success.as.idName;
        } else {
            return Error(Nothing, charptr, "Expecting identifier after type in lambda argument list");
        }

        // Add type to constructed SolsType
        addChildToSolsType(&type.as.success, typeNode.as.success.as.type, argName);
        parserConsume(parser);

        next = parserPeek(parser, 1);
        if (next.error) {
            return Error(Nothing, charptr, "Expecting a comma or closing bracket");
        }
        if (next.as.success.type == STT_CLOSE_PAREN) {
            parserConsume(parser);
            break;
        }
        if (next.as.success.type != STT_COMMA) {
            return Error(Nothing, charptr, "Expecting a comma or closing bracket");
        }
        parserConsume(parser);
    }

    // Parse type at the end
    ResultType(SolsNode, charptr) typeNode = parseType(parser);
    if (typeNode.error) {
        return Error(Nothing, charptr, typeNode.as.error);
    }

    type.as.success.returnType = malloc(sizeof(SolsType));
    *type.as.success.returnType = typeNode.as.success.as.type;

    // Add type to node
    node.as.success.as.type = type.as.success;

    // Skip newlines before the opening curly brace
    while (parserPeek(parser, 1).as.success.type == STT_LINE_END) {
        parserConsume(parser);
    }

    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace ({) for lambda body");
    }

    // Add node to parent
    addChildToSolsNode(parser->currentParent, node.as.success);

    // Parse code block
    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if(res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* lambdaNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(lambdaNode, codeBlock);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseDef(SolsParser* parser) {
    // Consume and validate the function name identifier
    ResultType(SolsToken, Nothing) nameTok = parserConsume(parser);
    if (nameTok.error || nameTok.as.success.type != STT_IDENTIFIER) {
        return Error(Nothing, charptr, "Expecting function name after 'def'");
    }

    ResultType(SolsToken, Nothing) openBracket = parserConsume(parser);
    if (openBracket.error || openBracket.as.success.type != STT_OPEN_PAREN) {
        return Error(Nothing, charptr, "Expecting '(' after function name in 'def'");
    }

    ResultType(SolsType, charptr) type = createSolsType(STT_FUN);
    if (type.error) {
        return Error(Nothing, charptr, type.as.error);
    }

    ResultType(SolsNode, charptr) node = createSolsNode(SNT_DEF);
    if (node.error) {
        return Error(Nothing, charptr, node.as.error);
    }

    // Add function name as the first child node
    ResultType(SolsNode, charptr) nameNode = createSolsNode(SNT_IDENTIFIER, nameTok.as.success.as.idName);
    if (nameNode.error) {
        return Error(Nothing, charptr, nameNode.as.error);
    }
    nameNode.as.success.line = nameTok.as.success.line;
    nameNode.as.success.accessArg = (GroundArg) {
        .type = VALREF,
        .value.refName = nameTok.as.success.as.idName
    };
    addChildToSolsNode(&node.as.success, nameNode.as.success);

    // Parse type signature
    for (;;) {
        ResultType(SolsToken, Nothing) next = parserPeek(parser, 1);
        if (next.error) {
            return Error(Nothing, charptr, "Expecting ')' at end of def argument list");
        }
        if (next.as.success.type == STT_CLOSE_PAREN) {
            parserConsume(parser);
            break;
        }

        if (type.error) {
            return Error(Nothing, charptr, type.as.error);
        }

        // Pattern of type, name, comma
        ResultType(SolsNode, charptr) typeNode = parseType(parser);
        if (typeNode.error) {
            return Error(Nothing, charptr, typeNode.as.error);
        }

        char* argName;
        next = parserPeek(parser, 1);

        if (next.as.success.type == STT_IDENTIFIER) {
            argName = next.as.success.as.idName;
        } else {
            return Error(Nothing, charptr, "Expecting identifier after type in def argument list");
        }

        // Add type to constructed SolsType
        addChildToSolsType(&type.as.success, typeNode.as.success.as.type, argName);
        parserConsume(parser);

        next = parserPeek(parser, 1);
        if (next.error) {
            return Error(Nothing, charptr, "Expecting a comma or closing bracket");
        }
        if (next.as.success.type == STT_CLOSE_PAREN) {
            parserConsume(parser);
            break;
        }
        if (next.as.success.type != STT_COMMA) {
            return Error(Nothing, charptr, "Expecting a comma or closing bracket");
        }
        parserConsume(parser);
    }

    // Parse return type after argument list
    ResultType(SolsNode, charptr) typeNode = parseType(parser);
    if (typeNode.error) {
        return Error(Nothing, charptr, typeNode.as.error);
    }

    type.as.success.returnType = malloc(sizeof(SolsType));
    *type.as.success.returnType = typeNode.as.success.as.type;

    // Add type to node
    node.as.success.as.type = type.as.success;

    // Skip newlines before the opening curly brace
    while (parserPeek(parser, 1).as.success.type == STT_LINE_END) {
        parserConsume(parser);
    }

    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace ({) for def body");
    }

    // Add node to parent
    addChildToSolsNode(parser->currentParent, node.as.success);

    // Parse code block
    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if (res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* defNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(defNode, codeBlock);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseFunctionCall(SolsParser* parser) {

    ResultType(SolsNode, charptr) node = createSolsNode(SNT_FUNCTION_CALL);
    if (node.error) {
        return Error(Nothing, charptr, node.as.error);
    }

    // The identifier (function name) was already parsed as a node right before '('
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting identifier before '(' for function call");
    }

    SolsNode callee = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--; // remove callee identifier node; we'll replace it with the call node

    addChildToSolsNode(&node.as.success, callee);
    node.as.success.line = callee.line;

    // Empty argument list: foo()
    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
    if (peek.error) {
        return Error(Nothing, charptr, "Expecting ')' or a value");
    }
    if (peek.as.success.type == STT_CLOSE_PAREN) {
        parserConsume(parser); // consume ')'
        addChildToSolsNode(parser->currentParent, node.as.success);
        return Success(Nothing, charptr, {});
    }

    // Parse each argument expression separated by commas until ')'
    for (;;) {
        ResultType(SolsTokens, charptr) resultTokens = createSolsTokens();
        if (resultTokens.error) {
            return Error(Nothing, charptr, resultTokens.as.error);
        }
        SolsTokens tokens = resultTokens.as.success;

        size_t curlys = 0;
        size_t parens = 0;

        for (;;) {
            peek = parserPeek(parser, 1);
            if (peek.error) {
                return Error(Nothing, charptr, "Expecting ')'");
            }

            if (peek.as.success.type == STT_OPEN_PAREN) parens++;
            if (peek.as.success.type == STT_CLOSE_PAREN) {
                if (parens == 0) break;
                parens--;
            }

            if (peek.as.success.type == STT_OPEN_CURLY) curlys++;
            if (peek.as.success.type == STT_CLOSE_CURLY) curlys--;

            if (curlys == 0 && parens == 0 && peek.as.success.type == STT_COMMA) {
                break;
            }

            addTokenToSolsTokens(&tokens, peek.as.success);
            parserConsume(parser);
        }

        ResultType(SolsParser, charptr) newParser = createSolsParser(&tokens);
        if (newParser.error) {
            return Error(Nothing, charptr, newParser.as.error);
        }
        newParser.as.success.currentParent = &newParser.as.success.output;

        ResultType(Nothing, charptr) parsed = parse(&newParser.as.success);
        if (parsed.error) {
            addToParserErrors(parser, parsed.as.error);
            return Success(Nothing, charptr, {});
        }

        if (newParser.as.success.output.children.count < 1) {
            return Error(Nothing, charptr, "Expecting a value before ',' or ')'");
        }

        // One argument expression -> one AST node
        addChildToSolsNode(&node.as.success, newParser.as.success.output.children.at[0]);

        // Consume ',' or ')'
        peek = parserConsume(parser);
        if (peek.error) {
            return Error(Nothing, charptr, "Expecting ')' or ','");
        }
        if (peek.as.success.type == STT_CLOSE_PAREN) {
            break;
        }
        if (peek.as.success.type != STT_COMMA) {
            return Error(Nothing, charptr, "Expecting ',' or ')'");
        }
    }

    // Add the fully-built call node once
    addChildToSolsNode(parser->currentParent, node.as.success);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseReturn(SolsParser* parser) {

    // Collect tokens for node
    ResultType(SolsTokens, charptr) tokens = createSolsTokens();
    if (tokens.error) {
        return Error(Nothing, charptr, tokens.as.error);
    }

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);
    if (peek.error) return Error(Nothing, charptr, "ruh roh");

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        // Return and puts share the same high precedence
        if (getPrecedence(&peek.as.success) <= STP_PUTS) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_RETURN);
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) returnParser = createSolsParser(&tokens.as.success);
    if (returnParser.error) return Error(Nothing, charptr, returnParser.as.error);
    returnParser.as.success.currentParent = &returnParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&returnParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    // Copy nodes into the sols node
    for (size_t i = 0; i < returnParser.as.success.output.children.count; i++) {
        addChildToSolsNode(&node.as.success, returnParser.as.success.output.children.at[i]);
    }

    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseUse(SolsParser* parser) {
    ResultType(SolsToken, Nothing) name = parserConsume(parser);
    if (name.error) {
        return Error(Nothing, charptr, "Expecting identifier or string after 'use'");
    }
    if (name.as.success.type == STT_IDENTIFIER) {
        ResultType(SolsNode, charptr) node = createSolsNode(SNT_USE);
        if (node.error) {
            return Error(Nothing, charptr, node.as.error);
        }
        node.as.success.as.idName = name.as.success.as.idName;
        addChildToSolsNode(parser->currentParent, node.as.success);
    } else if (name.as.success.type == STT_LITERAL && name.as.success.as.literal.type == SLT_STRING) {
        ResultType(SolsNode, charptr) node = createSolsNode(SNT_LOCAL_USE);
        if (node.error) {
            return Error(Nothing, charptr, node.as.error);
        }
        node.as.success.as.idName = name.as.success.as.literal.as.stringv;
        addChildToSolsNode(parser->currentParent, node.as.success);

    } else {
        return Error(Nothing, charptr, "Expecting identifier or string after 'use'");
    }

    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseInlineGround(SolsParser* parser) {
    ResultType(SolsToken, Nothing) token = parserPeek(parser, 0);
    if (token.error) {
        return Error(Nothing, charptr, "ruh roh");
    }
    ResultType(SolsNode, charptr) newNode = createSolsNode(SNT_GROUND, token.as.success.as.inlineGround);
    if (newNode.error) {
        return Error(Nothing, charptr, newNode.as.error);
    }

    addChildToSolsNode(parser->currentParent, newNode.as.success);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseOpenParen(SolsParser* parser) {
    size_t parenCount = 1;
    size_t curlyCount = 0;
    SolsTokens tokens = ({
        ResultType(SolsTokens, charptr) _result = createSolsTokens();
        if (_result.error) {
            return Error(Nothing, charptr, _result.as.error);
        }
        _result.as.success;
    });
    // Collect tokens
    for (;;) {
        ResultType(SolsToken, Nothing) token = parserConsume(parser);
        if (token.error) {
            return Error(Nothing, charptr, "Expecting ')'");
        }
        bool done = false;
        switch (token.as.success.type) {
            case STT_OPEN_PAREN:
                parenCount++;
                break;
            case STT_CLOSE_PAREN:
                parenCount--;
                if (parenCount == 0) {
                    if (curlyCount == 0) {
                        done = true;
                    } else {
                        return Error(Nothing, charptr, "Expecting '}' before ')'");
                    }
                }
                break;
            case STT_OPEN_CURLY:
                curlyCount++;
                break;
            case STT_CLOSE_CURLY:
                if (curlyCount == 0) {
                    return Error(Nothing, charptr, "Extra closing curly brace inside ()");
                }
                curlyCount--;
                break;
            default:
                break;
        }
        if (done) break;
        addTokenToSolsTokens(&tokens, token.as.success);
    }
    // Parse tokens
    ResultType(SolsParser, charptr) newParser = createSolsParser(&tokens);
    if (newParser.error) {
        return Error(Nothing, charptr, newParser.as.error);
    }
    newParser.as.success.currentParent = &newParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&newParser.as.success);
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
    }
    // Add node to parent
    newParser.as.success.output.type = SNT_EXPR_IN_PAREN;
    addChildToSolsNode(parser->currentParent, newParser.as.success.output);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseCloseParen(SolsParser* parser) {
    (void)parser;
    return Error(Nothing, charptr, "Extra closing parentheses");
}

static inline ResultType(Nothing, charptr) parseConstructor(SolsParser* parser) {
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_CONSTRUCTOR);
    ResultType(SolsType, charptr) type = createSolsType(STT_FUN);
    if (type.error) {
        return Error(Nothing, charptr, type.as.error);
    }
    type.as.success.returnType = malloc(sizeof(SolsType));
    if (type.as.success.returnType == NULL) {
        return Error(Nothing, charptr, "Failed to allocate memory for return type");
    }
    type.as.success.returnType->type = STT_NONE;
    if (node.error) {
        return Error(Nothing, charptr, node.as.error);
    }
    ResultType(SolsToken, Nothing) openParen = parserConsume(parser);
    if (openParen.error || openParen.as.success.type != STT_OPEN_PAREN) {
        return Error(Nothing, charptr, "Expecting '('");
    }
    // Parse type signature
    for (;;) {
        ResultType(SolsToken, Nothing) next = parserPeek(parser, 1);
        if (next.error) {
            return Error(Nothing, charptr, "Expecting ')' at end of constructor argument list");
        }
        if (next.as.success.type == STT_CLOSE_PAREN) {
            parserConsume(parser);
            break;
        }

        // Pattern of type, name, comma

        SolsType tmpType;

        if (next.as.success.type == STT_TYPE) {
            tmpType = next.as.success.as.type;
        } else if (next.as.success.type == STT_IDENTIFIER) {
            tmpType = createIdentifiedSolsType(next.as.success.as.idName).as.success;
        } else {
            return Error(Nothing, charptr, "Expecting a type or identifier of type in constructor argument list");
        }

        parserConsume(parser);

        char* argName;
        next = parserPeek(parser, 1);

        if (next.as.success.type == STT_IDENTIFIER) {
            argName = next.as.success.as.idName;
        } else {
            return Error(Nothing, charptr, "Expecting identifier after type in constructor argument list");
        }

        // Add type to constructed SolsType
        addChildToSolsType(&type.as.success, tmpType, argName);
        parserConsume(parser);

        next = parserPeek(parser, 1);
        if (next.error) {
            return Error(Nothing, charptr, "Expecting a comma or closing bracket");
        }
        if (next.as.success.type == STT_CLOSE_PAREN) {
            parserConsume(parser);
            break;
        }
        if (next.as.success.type != STT_COMMA) {
            return Error(Nothing, charptr, "Expecting a comma or closing bracket");
        }
        parserConsume(parser);
    }

    // Add type to node
    node.as.success.as.type = type.as.success;

    // Skip newlines before the opening curly brace
    while (parserPeek(parser, 1).as.success.type == STT_LINE_END) {
        parserConsume(parser);
    }

    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace ({) for constructor body");
    }

    // Add node to parent
    addChildToSolsNode(parser->currentParent, node.as.success);

    // Parse code block
    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if (res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* constructorNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(constructorNode, codeBlock);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseDestructor(SolsParser* parser) {
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_DESTRUCTOR);
    ResultType(SolsType, charptr) type = createSolsType(STT_FUN);
    if (type.error) {
        return Error(Nothing, charptr, type.as.error);
    }
    type.as.success.returnType = malloc(sizeof(SolsType));
    if (type.as.success.returnType == NULL) {
        return Error(Nothing, charptr, "Failed to allocate memory for return type");
    }
    type.as.success.returnType->type = STT_NONE;

    // Skip newlines before the opening curly brace
    while (parserPeek(parser, 1).as.success.type == STT_LINE_END) {
        parserConsume(parser);
    }

    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace ({) for destructor body");
    }

    // Add node to parent
    addChildToSolsNode(parser->currentParent, node.as.success);

    // Parse code block
    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if (res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* constructorNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(constructorNode, codeBlock);
    return Success(Nothing, charptr, {});

}

static inline ResultType(Nothing, charptr) parseDuplicator(SolsParser* parser) {
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_DUPLICATOR);
    ResultType(SolsType, charptr) type = createSolsType(STT_FUN);
    if (type.error) {
        return Error(Nothing, charptr, type.as.error);
    }
    type.as.success.returnType = malloc(sizeof(SolsType));
    if (type.as.success.returnType == NULL) {
        return Error(Nothing, charptr, "Failed to allocate memory for return type");
    }
    type.as.success.returnType->type = STT_NONE;

    // Skip newlines before the opening curly brace
    while (parserPeek(parser, 1).as.success.type == STT_LINE_END) {
        parserConsume(parser);
    }

    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace ({) for duplicator body");
    }

    // Add node to parent
    addChildToSolsNode(parser->currentParent, node.as.success);

    // Parse code block
    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if (res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* constructorNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(constructorNode, codeBlock);
    return Success(Nothing, charptr, {});

}

static inline ResultType(Nothing, charptr) parseStructAs(SolsParser* parser) {
    ResultType(SolsNode, charptr) node = createSolsNode(SNT_STRUCT_AS);
    ResultType(SolsType, charptr) type = createSolsType(STT_FUN);
    if (type.error) {
        return Error(Nothing, charptr, type.as.error);
    }
    type.as.success.returnType = malloc(sizeof(SolsType));
    if (type.as.success.returnType == NULL) {
        return Error(Nothing, charptr, "Failed to allocate memory for return type");
    }

    ResultType(SolsToken, Nothing) typeName = parserConsume(parser);
    if (typeName.error) {
        return Error(Nothing, charptr, "Expecting type name after 'as'");
    }
    if (typeName.as.success.type != STT_IDENTIFIER && typeName.as.success.type != STT_TYPE) {
        return Error(Nothing, charptr, "Expecting type name after 'as'");
    }

    SolsNode typeNode;
    if (typeName.as.success.type == STT_IDENTIFIER) {
        ResultType(SolsType, charptr) tmp = createIdentifiedSolsType(typeName.as.success.as.idName);
        if (tmp.error) {
            return Error(Nothing, charptr, tmp.as.error);
        }
        ResultType(SolsNode, charptr) tmpNode = createSolsNode(SNT_TYPE, tmp.as.success);
        if (tmpNode.error) {
            return Error(Nothing, charptr, tmpNode.as.error);
        }
        typeNode = tmpNode.as.success;
    } else if (typeName.as.success.type == STT_TYPE) {
        ResultType(SolsNode, charptr) tmp = createSolsNode(SNT_TYPE, typeName.as.success.as.type);
        if (tmp.error) {
            return Error(Nothing, charptr, tmp.as.error);
        }
        typeNode = tmp.as.success;
    }

    addChildToSolsNode(&node.as.success, typeNode);

    *type.as.success.returnType = ({
        SolsType tmpType;
        if (typeName.as.success.type == STT_IDENTIFIER) {
            ResultType(SolsType, charptr) _result = createIdentifiedSolsType(typeName.as.success.as.idName);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            tmpType = _result.as.success;
        } else if (typeName.as.success.type == STT_TYPE) {
            tmpType = typeName.as.success.as.type;
        }
        tmpType;
    });

    node.as.success.as.type = type.as.success;

    // Skip newlines before the opening curly brace
    while (parserPeek(parser, 1).as.success.type == STT_LINE_END) {
        parserConsume(parser);
    }

    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting opening curly brace ({) for duplicator body");
    }

    // Add node to parent
    addChildToSolsNode(parser->currentParent, node.as.success);

    // Parse code block
    ResultType(Nothing, charptr) res = parseCodeBlock(parser);
    if (res.error) return res;

    // Last child of parent is code block, we need to move it
    SolsNode codeBlock = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    parser->currentParent->children.count--;

    // We need to get the actual node from the parent to modify it
    SolsNode* constructorNode = &parser->currentParent->children.at[parser->currentParent->children.count - 1];
    addChildToSolsNode(constructorNode, codeBlock);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseGenericDef(SolsParser* parser) {
    SolsNode genericNode = ({
        ResultType(SolsNode, charptr) _result = createSolsNode(SNT_GENERIC);
        if (_result.error) {
            return Error(Nothing, charptr, _result.as.error);
        }
        _result.as.success;
    });

    ResultType(SolsToken, Nothing) currentIdent = parserConsume(parser);
    for (;;) {
        // error check
        if (currentIdent.error || currentIdent.as.success.type != STT_IDENTIFIER) {
            return Error(Nothing, charptr, "Expecting identifier in generics definition");
        }

        ResultType(SolsNode, charptr) identNode = createSolsNode(SNT_IDENTIFIER, currentIdent.as.success.as.idName);
        if (identNode.error) {
            return Error(Nothing, charptr, identNode.as.error);
        }
        addChildToSolsNode(&genericNode, identNode.as.success);


        // get the next token
        ResultType(SolsToken, Nothing) nextToken = parserConsume(parser);

        if (nextToken.error) {
            return Error(Nothing, charptr, "Expecting ']', ',' or 'as'.");
        }


        if (nextToken.as.success.type == STT_CLOSE_SQUARE) { // end of generic def
            break;
        } else if (nextToken.as.success.type == STT_COMMA) { // they want to specify another type / identifier
            currentIdent = parserConsume(parser);
        } else { // TODO
            return Error(Nothing, charptr, "FIXME: handle 'as' keyword");
        }
    }

    addChildToSolsNode(parser->currentParent, genericNode);
    return Success(Nothing, charptr, {});
}

static inline ResultType(Nothing, charptr) parseStruct(SolsParser* parser) {
    // Get struct name
    SolsNode structNode = ({
        ResultType(SolsNode, charptr) _result = createSolsNode(SNT_STRUCT);
        if (_result.error) {
            return Error(Nothing, charptr, _result.as.error);
        }
        _result.as.success;
    });
    ResultType(SolsToken, Nothing) nameTok = parserConsume(parser);
    if (nameTok.error || nameTok.as.success.type != STT_IDENTIFIER) {
        return Error(Nothing, charptr, "Expecting identifier after 'struct'");
    }
    structNode.as.idName = nameTok.as.success.as.idName;

    ResultType(SolsToken, Nothing) nextToken = parserConsume(parser);
    if (!nextToken.error) {

        // if we have an opening square bracket, it means we're defining a generic
        if (nextToken.as.success.type == STT_OPEN_SQUARE) {
            ResultType(Nothing, charptr) genericNode = parseGenericDef(parser);
            if (genericNode.error) {
                return Error(Nothing, charptr, genericNode.as.error);
            }

            addChildToSolsNode(&structNode, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
            parser->currentParent->children.count--;

            ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
            if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
                return Error(Nothing, charptr, "Expecting '{' after generic definition.");
            }
        }

        // otherwise we expect an openning curly bracket to signify the start of the struct
        else if (nextToken.as.success.type != STT_OPEN_CURLY) {
            return Error(Nothing, charptr, "Expecting '{' after struct identifier");
        }

    }
    // Ignore new lines between struct and opening curly brace
    for (;;) {
        ResultType(SolsToken, Nothing) token = parserPeek(parser, 1);
        if (token.error) {
            return Error(Nothing, charptr, "Expecting '{' after 'struct'");
        }
        if (token.as.success.type == STT_LINE_END) {
            parserConsume(parser);
        } else {
            break;
        }
    }
    for (;;) {
        bool done = false;
        // Skip newlines between struct values
        for (;;) {
            ResultType(SolsToken, Nothing) token = parserPeek(parser, 1);
            if (token.error) {
                return Error(Nothing, charptr, "Expecting '}' to end struct");
            }
            if (token.as.success.type == STT_LINE_END) {
                parserConsume(parser);
            }
            else if (token.as.success.type == STT_CLOSE_CURLY) {
                done = true;
                parserConsume(parser);
                break;
            } else {
                break;
            }
        }
        if (done) break;

        bool private = false;
        bool protected = false;

        // key = value\n
        SolsToken keyTok = ({
            ResultType(SolsToken, Nothing) _result = parserConsume(parser);
            if (_result.error) {
                return Error(Nothing, charptr, "Expecting struct key");
            }
            _result.as.success;
        });
        if (keyTok.type == STT_KW_PRIVATE) {
            // private key = value
            private = true;

            ResultType(SolsToken, Nothing) result = parserConsume(parser);
            if (result.error) {
                return Error(Nothing, charptr, "Expecting identifier after 'private'");
            }
            keyTok = result.as.success;
        }
        if (keyTok.type == STT_KW_PROTECTED) {
            // protected key = value
            protected = true;

            ResultType(SolsToken, Nothing) result = parserConsume(parser);
            if (result.error) {
                return Error(Nothing, charptr, "Expecting identifier after 'protected'");
            }
            keyTok = result.as.success;
        }
        if (keyTok.type == STT_KW_DEF) {
            // def fnName(Arg arg1, Arg arg2, ...) ReturnType {}
            ResultType(Nothing, charptr) defNode = parseDef(parser);
            if (defNode.error) {
                return Error(Nothing, charptr, defNode.as.error);
            }
            if (protected) parser->currentParent->children.at[parser->currentParent->children.count - 1].type = SNT_DEF_PROTECTED;
            if (private) parser->currentParent->children.at[parser->currentParent->children.count - 1].type = SNT_DEF_PRIVATE;
            addChildToSolsNode(&structNode, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
            parser->currentParent->children.count--;
            continue;
        }
        if (keyTok.type == STT_KW_CONSTRUCTOR) {
            // constructor(Arg arg1, Arg arg2, ...) {}
            if (private) {
                return Error(Nothing, charptr, "Constructor cannot be private");
            }
            if (protected) {
                return Error(Nothing, charptr, "Constructor cannot be protected");
            }
            ResultType(Nothing, charptr) constructorNode = parseConstructor(parser);
            if (constructorNode.error) {
                return Error(Nothing, charptr, constructorNode.as.error);
            }
            addChildToSolsNode(&structNode, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
            parser->currentParent->children.count--;
            continue;
        }
        if (keyTok.type == STT_KW_DESTRUCTOR) {
            // destructor {}
            if (private) {
                return Error(Nothing, charptr, "Destructor cannot be private");
            }
            if (protected) {
                return Error(Nothing, charptr, "Destructor cannot be protected");
            }
            ResultType(Nothing, charptr) destructorNode = parseDestructor(parser);
            if (destructorNode.error) {
                return Error(Nothing, charptr, destructorNode.as.error);
            }
            addChildToSolsNode(&structNode, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
            parser->currentParent->children.count--;
            continue;
        }
        if (keyTok.type == STT_KW_DUPLICATOR) {
            // duplicator {}
            if (private) {
                return Error(Nothing, charptr, "Duplicator cannot be private");
            }
            if (protected) {
                return Error(Nothing, charptr, "Duplicator cannot be protected");
            }
            ResultType(Nothing, charptr) duplicatorNode = parseDuplicator(parser);
            if (duplicatorNode.error) {
                return Error(Nothing, charptr, duplicatorNode.as.error);
            }
            addChildToSolsNode(&structNode, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
            parser->currentParent->children.count--;
            continue;
        }
        if (keyTok.type == STT_KW_AS) {
            if (private) {
                return Error(Nothing, charptr, "as method cannot be private");
            }
            if (protected) {
                return Error(Nothing, charptr, "as method cannot be protected");
            }
            ResultType(Nothing, charptr) asNode = parseStructAs(parser);
            if (asNode.error) {
                return Error(Nothing, charptr, asNode.as.error);
            }
            addChildToSolsNode(&structNode, parser->currentParent->children.at[parser->currentParent->children.count - 1]);
            parser->currentParent->children.count--;
            continue;
        }
        if (keyTok.type != STT_IDENTIFIER) {
            return Error(Nothing, charptr, "Expecting struct key");
        }
        SolsToken setTok = ({
            ResultType(SolsToken, Nothing) _result = parserConsume(parser);
            if (_result.error) {
                return Error(Nothing, charptr, "Expecting '=' after struct key");
            }
            _result.as.success;
        });
        if (setTok.type != STT_OP_SET) {
            return Error(Nothing, charptr, "Expecting '=' after struct key");
        }
        SolsTokens tokens = ({
            ResultType(SolsTokens, charptr) _result = createSolsTokens();
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        });
        // Collect tokens for value
        if (parserPeek(parser, 1).error) {
            return Error(Nothing, charptr, "Expecting value after '='");
        }
        for (;;) {
            ResultType(SolsToken, Nothing) token = parserPeek(parser, 1);
            if (token.error) {
                break;
            }
            if (getPrecedence(&token.as.success) <= STP_NEWLINE) {
                break;
            }
            addTokenToSolsTokens(&tokens, token.as.success);
            parserConsume(parser);
        }
        // Parse value
        SolsParser newParser = ({
            ResultType(SolsParser, charptr) _result = createSolsParser(&tokens);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        });
        newParser.currentParent = &newParser.output;
        ResultType(Nothing, charptr) parsed = parse(&newParser);
        if (parsed.error) {
            addToParserErrors(parser, parsed.as.error);
        }
        // Construct set node
        SolsNode setNode = ({
            ResultType(SolsNode, charptr) _result = createSolsNode(SNT_OP_SET);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        });
        if (protected) setNode.type = SNT_SET_PROTECTED;
        if (private) setNode.type = SNT_SET_PRIVATE;
        addChildToSolsNode(&setNode, ({
            ResultType(SolsNode, charptr) _result = createSolsNode(SNT_IDENTIFIER, keyTok.as.idName);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        }));
        addChildToSolsNode(&setNode, newParser.output.children.at[0]);

        // Add set node to struct node
        addChildToSolsNode(&structNode, setNode);
    }
    // Add struct node to parent
    addChildToSolsNode(parser->currentParent, structNode);
    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parseNew(SolsParser* parser) {
    ResultType(SolsNode, charptr) newNode = createSolsNode(SNT_NEW);
    if (newNode.error) {
        return Error(Nothing, charptr, newNode.as.error);
    }
    ResultType(SolsNode, charptr) typeNode = parseType(parser);
    if (typeNode.error) {
        return Error(Nothing, charptr, typeNode.as.error);
    }
    newNode.as.success.as.type = typeNode.as.success.as.type;
    addChildToSolsNode(parser->currentParent, newNode.as.success);
    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parseDot(SolsParser* parser) {
    ResultType(SolsNode, charptr) newNode = createSolsNode(SNT_DOT);
    if (newNode.error) {
        return Error(Nothing, charptr, newNode.as.error);
    }
    if (parser->currentParent->children.count < 1) {
        return Error(Nothing, charptr, "Expecting value before '.'");
    }
    SolsNode left = parser->currentParent->children.at[parser->currentParent->children.count - 1];
    ResultType(SolsToken, Nothing) right = parserConsume(parser);
    if (right.error || right.as.success.type != STT_IDENTIFIER) {
        return Error(Nothing, charptr, "Expecting identifier after '.'");
    }
    addChildToSolsNode(&newNode.as.success, left);
    parser->currentParent->children.count--;
    addChildToSolsNode(&newNode.as.success, ({
        ResultType(SolsNode, charptr) _result = createSolsNode(SNT_IDENTIFIER, right.as.success.as.idName);
        if (_result.error) {
            return Error(Nothing, charptr, _result.as.error);
        }
        _result.as.success;
    }));

    addChildToSolsNode(parser->currentParent, newNode.as.success);
    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parseEnum(SolsParser* parser) {
    SolsNode enumNode = ({
        ResultType(SolsNode, charptr) _result = createSolsNode(SNT_ENUM);
        if (_result.error) {
            return Error(Nothing, charptr, _result.as.error);
        }
        _result.as.success;
    });
    ResultType(SolsToken, Nothing) nameTok = parserConsume(parser);
    if (nameTok.error || nameTok.as.success.type != STT_IDENTIFIER) {
        return Error(Nothing, charptr, "Expecting identifier after 'enum'");
    }
    enumNode.as.idName = nameTok.as.success.as.idName;
    ResultType(SolsToken, Nothing) openCurly = parserConsume(parser);
    if (openCurly.error || openCurly.as.success.type != STT_OPEN_CURLY) {
        return Error(Nothing, charptr, "Expecting '{' after enum identifier");
    }
    for (;;) {
        // Skip newlines between enum values
        bool isDone = false;
        for (;;) {
            ResultType(SolsToken, Nothing) token = parserPeek(parser, 1);
            if (token.error) {
                return Error(Nothing, charptr, "Expecting '}' to end enum");
            }
            if (token.as.success.type == STT_LINE_END) {
                parserConsume(parser);
            } else if (token.as.success.type == STT_CLOSE_CURLY) {
                isDone = true;
                parserConsume(parser);
                break;
            }
            else {
                break;
            }
        }
        if (isDone) break;

        // Get identifier
        ResultType(SolsToken, Nothing) idTok = parserConsume(parser);
        if (idTok.error || idTok.as.success.type != STT_IDENTIFIER) {
            return Error(Nothing, charptr, "Expecting identifier after enum value");
        }
        // Add enum value to node
        addChildToSolsNode(&enumNode, ({
            ResultType(SolsNode, charptr) _result = createSolsNode(SNT_IDENTIFIER, idTok.as.success.as.idName);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        }));

        // Check for comma
        ResultType(SolsToken, Nothing) comma = parserConsume(parser);
        if (comma.error || comma.as.success.type != STT_COMMA) {
            return Error(Nothing, charptr, "Expecting ',' after enum value");
        }
    }
    addChildToSolsNode(parser->currentParent, enumNode);
    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parseAs(SolsParser* parser) {
    ResultType(SolsNode, charptr) asNode = createSolsNode(SNT_AS);
    if (asNode.error) {
        return Error(Nothing, charptr, asNode.as.error);
    }
    // Get the previous node
    if (parser->output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting value before 'as'");
    }
    addChildToSolsNode(&asNode.as.success, parser->output.children.at[parser->output.children.count - 1]);
    parser->output.children.count--;
    // Get the type
    ResultType(SolsToken, Nothing) right = parserConsume(parser);
    if (right.error) {
        return Error(Nothing, charptr, "Expecting type after 'as'");
    }
    if (right.as.success.type == STT_TYPE) {
        SolsNode typeNode = ({
            ResultType(SolsNode, charptr) _result = createSolsNode(SNT_TYPE, right.as.success.as.type);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        });
        addChildToSolsNode(&asNode.as.success, typeNode);
    } else if (right.as.success.type == STT_IDENTIFIER) {
        ResultType(SolsType, charptr) type = createIdentifiedSolsType(right.as.success.as.idName);
        if (type.error) {
            return Error(Nothing, charptr, type.as.error);
        }
        SolsNode typeNode = ({
            ResultType(SolsNode, charptr) _result = createSolsNode(SNT_TYPE, type.as.success);
            if (_result.error) {
                return Error(Nothing, charptr, _result.as.error);
            }
            _result.as.success;
        });
        addChildToSolsNode(&asNode.as.success, typeNode);
    } else {
        return Error(Nothing, charptr, "Expecting type after 'as'");
    }
    addChildToSolsNode(parser->currentParent, asNode.as.success);
    // Add type to node
    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parseOpenSquare(SolsParser* parser) {
    ResultType(SolsNode, charptr) openSquare = createSolsNode(SNT_GENERIC_INIT);
    if (openSquare.error) {
        return Error(Nothing, charptr, openSquare.as.error);
    }

    if (parser->current > 0) {
        parser->current--;
        if (parser->currentParent->children.count > 0) {
            parser->currentParent->children.count--;
        }
    } else {
        return Error(Nothing, charptr, "Identifier required before open square");
    }

    ResultType(SolsNode, charptr) typeNode = parseType(parser);
    if (typeNode.error) {
        return Error(Nothing, charptr, typeNode.as.error);
    }

    openSquare.as.success.as.type = typeNode.as.success.as.type;

    addChildToSolsNode(parser->currentParent, openSquare.as.success);
    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parseSizeOf(SolsParser* parser) {

    ResultType(SolsNode, charptr) node = createSolsNode(SNT_SIZE_OF);

    ResultType(SolsToken, Nothing) peek = parserPeek(parser, 0);

    ResultType(SolsTokens, charptr) tokens = createSolsTokens();

    for (;;) {
        ResultType(SolsToken, Nothing) peek = parserPeek(parser, 1);
        if (peek.error) break;
        if (getPrecedence(&peek.as.success) <= STP_COMPARE) {
            break;
        }
        parserConsume(parser);
        addTokenToSolsTokens(&tokens.as.success, peek.as.success);
    }

    // Create node
    if (node.error) return Error(Nothing, charptr, node.as.error);
    node.as.success.line = peek.as.success.line;

    // Parse selected tokens
    ResultType(SolsParser, charptr) putsParser = createSolsParser(&tokens.as.success);
    if (putsParser.error) return Error(Nothing, charptr, putsParser.as.error);
    putsParser.as.success.currentParent = &putsParser.as.success.output;
    ResultType(Nothing, charptr) parsed = parse(&putsParser.as.success);

    // Add any error messages from parsing
    if (parsed.error) {
        addToParserErrors(parser, parsed.as.error);
        return Success(Nothing, charptr, {});
    }

    if (putsParser.as.success.output.children.count < 1) {
        return Error(Nothing, charptr, "Expecting token after 'sizeof'");
    }

    addChildToSolsNode(&node.as.success, putsParser.as.success.output.children.at[0]);
    addChildToSolsNode(parser->currentParent, node.as.success);

    return Success(Nothing, charptr, {});

}

Interactive parserDebugger = {
    .callbacks.at = NULL
};

int parserDebuggerDump(size_t argc, char** argv, void* ctx) {
    SolsParser* parser = (SolsParser*)ctx;
    printSolsNode(parser->currentParent);
    return 0;
}

void pragmaParser(SolsParser* parser) {
    if (parserDebugger.callbacks.at == NULL) {
        addCallback(&parserDebugger, parserDebuggerDump, "dump");
    }
    runInteractive(&parserDebugger, parser);
}

ResultType(Nothing, charptr) parsePragma(SolsParser* parser) {
    SolsToken nextToken = ({
        ResultType(SolsToken, Nothing) _tmp = parserConsume(parser);
        if (_tmp.error) {
            return Error(Nothing, charptr, "Expecting identifier after 'pragma'");
        }
        _tmp.as.success;
    });
    if (nextToken.type != STT_IDENTIFIER) {
        return Error(Nothing, charptr, "Expecting identifier after 'pragma'");
    }
    if (strcmp(nextToken.as.idName, "parser") == 0) {
        // Enter parser pragma mode
        pragmaParser(parser);
    }

    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) parse(SolsParser* parser) {
    parser->currentParent = &parser->output;
    for (;;) {
        ResultType(SolsToken, Nothing) token = parserConsume(parser);
        if (token.error) {
            break;
        }
        switch (token.as.success.type) {
            case STT_IDENTIFIER: PARSER_HANDLE(Identifier);
            case STT_LITERAL: PARSER_HANDLE(Literal);
            case STT_KW_PUTS: PARSER_HANDLE(Puts);
            case STT_KW_IF: PARSER_HANDLE(If);
            case STT_KW_ELSE: PARSER_HANDLE(Else);
            case STT_KW_WHILE: PARSER_HANDLE(While);
            case STT_KW_GROUND: PARSER_HANDLE(InlineGround);
            case STT_KW_LAMBDA: PARSER_HANDLE(Lambda);
            case STT_KW_RETURN: PARSER_HANDLE(Return);
            case STT_KW_STRUCT: PARSER_HANDLE(Struct);
            case STT_KW_ENUM: PARSER_HANDLE(Enum);
            case STT_KW_NEW: PARSER_HANDLE(New);
            case STT_KW_USE: PARSER_HANDLE(Use);
            case STT_KW_DEF: PARSER_HANDLE(Def);
            case STT_OP_SET: PARSER_HANDLE(Set);
            case STT_OP_ADD: PARSER_HANDLE(Add);
            case STT_OP_SUB: PARSER_HANDLE(Sub);
            case STT_OP_MUL: PARSER_HANDLE(Mul);
            case STT_OP_DIV: PARSER_HANDLE(Div);
            case STT_OP_EQUAL: PARSER_HANDLE(Equal);
            case STT_OP_INEQUAL: PARSER_HANDLE(Inequal);
            case STT_OP_GREATER: PARSER_HANDLE(Greater);
            case STT_OP_LESSER: PARSER_HANDLE(Lesser);
            case STT_OP_EQGREATER: PARSER_HANDLE(EqGreater);
            case STT_OP_EQLESSER: PARSER_HANDLE(EqLesser);
            case STT_OPEN_CURLY: PARSER_HANDLE(CodeBlock);
            case STT_CLOSE_CURLY: PARSER_HANDLE(CloseCurly);
            case STT_KW_AS: PARSER_HANDLE(As);
            case STT_KW_SIZEOF: PARSER_HANDLE(SizeOf);
            case STT_KW_PRAGMA: PARSER_HANDLE(Pragma);
            case STT_OPEN_PAREN: {
                if (parser->output.children.count > 0 &&
                    (parser->output.children.at[parser->output.children.count - 1].type == SNT_IDENTIFIER
                    || parser->output.children.at[parser->output.children.count - 1].type == SNT_DOT
                    || parser->output.children.at[parser->output.children.count - 1].type == SNT_GENERIC_INIT)) {
                    PARSER_HANDLE(FunctionCall);
                } else {
                    PARSER_HANDLE(OpenParen);
                }
            }
            case STT_CLOSE_PAREN: PARSER_HANDLE(CloseParen);
            case STT_OPEN_SQUARE: PARSER_HANDLE(OpenSquare);
            case STT_DOT: PARSER_HANDLE(Dot);
            case STT_KW_CONSTRUCTOR: {
                createParserError(parser, "'constructor' must be used inside a struct definition");
                break;
            }
            case STT_KW_DESTRUCTOR: {
                createParserError(parser, "'destructor' must be used inside a struct definition");
                break;
            }
            case STT_KW_DUPLICATOR: {
                createParserError(parser, "'duplicator' must be used inside a struct definition");
                break;
            }
            case STT_KW_PRIVATE: {
                createParserError(parser, "'private' must be used inside a struct definition");
                break;
            }
            case STT_KW_PROTECTED: {
                createParserError(parser, "'protected' must be used inside a struct definition");
                break;
            }
        }
    }
    if (parser->errors.count > 0) {
        Estr estr = CREATE_ESTR("");
        for (size_t i = 0; i < parser->errors.count; i++) {
            APPEND_ESTR(estr, parser->errors.at[i]);
            APPEND_ESTR(estr, "\n");
        }
        return Error(Nothing, charptr, estr.str);
    }
    return Success(Nothing, charptr, {});
}

ResultType(SolsToken, Nothing) parserLookAt(SolsParser* parser, size_t where) {
    if (parser->input == NULL) {
        return Error(SolsToken, Nothing, {});
    }
    if (where >= parser->input->count) {
        return Error(SolsToken, Nothing, {});
    }
    return Success(SolsToken, Nothing, parser->input->at[where]);
}

ResultType(SolsToken, Nothing) parserPeek(SolsParser* parser, int64_t ahead) {
    if (parser->input == NULL) {
        return Error(SolsToken, Nothing, {});
    }
    if (parser->current + ahead - 1 >= parser->input->count) {
        return Error(SolsToken, Nothing, {});
    }
    return Success(SolsToken, Nothing, parser->input->at[parser->current + ahead - 1]);
}

ResultType(SolsToken, Nothing) parserConsume(SolsParser* parser) {
    if (parser->input == NULL) {
        return Error(SolsToken, Nothing, {});
    }
    if (parser->current >= parser->input->count) {
        return Error(SolsToken, Nothing, {});
    }
    return Success(SolsToken, Nothing, parser->input->at[parser->current ++]);
}
