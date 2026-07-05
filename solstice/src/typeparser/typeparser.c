#include "typeparser.h"
#include "../lexer/SolsToken.h"
#include "../include/error.h"
#include <string.h>

ResultType(SolsType, charptr) parseType(SolsTokens* in, size_t* index) {
    if (*index >= in->count) {
        return Error(SolsType, charptr, "Unexpected end of tokens while parsing type");
    }

    SolsToken* token = &in->at[*index];

    if (token->type == STT_TYPE) {
        // It's already a basic type token
        ResultType(SolsType, charptr) res = copySolsType(&token->as.type);
        (*index)++;
        return res;
    }

    if (token->type == STT_IDENTIFIER) {
        if (strcmp(token->as.idName, "fun") == 0) {
            (*index)++; // skip fun
            if (*index >= in->count || in->at[*index].type != STT_OPEN_PAREN) {
                return Error(SolsType, charptr, "Expected '(' after 'fun' in type signature");
            }
            (*index)++; // skip (

            ResultType(SolsType, charptr) funTypeRes = createSolsType(STT_FUN);
            if (funTypeRes.error) return funTypeRes;
            SolsType funType = funTypeRes.as.success;

            if (*index < in->count && in->at[*index].type != STT_CLOSE_PAREN) {
                for (;;) {
                    ResultType(SolsType, charptr) argType = parseType(in, index);
                    if (argType.error) {
                        freeSolsType(&funType);
                        return argType;
                    }
                    addChildToSolsType(&funType, argType.as.success, NULL);
                    freeSolsType(&argType.as.success); // addChildToSolsType copies it

                    if (*index < in->count && in->at[*index].type == STT_COMMA) {
                        (*index)++; // skip comma
                    } else {
                        break;
                    }
                }
            }

            if (*index >= in->count || in->at[*index].type != STT_CLOSE_PAREN) {
                freeSolsType(&funType);
                return Error(SolsType, charptr, "Expected ')' after function arguments in type signature");
            }
            (*index)++; // skip )

            // Return type
            ResultType(SolsType, charptr) retType = parseType(in, index);
            if (retType.error) {
                freeSolsType(&funType);
                return retType;
            }
            
            // Allocate memory for returnType pointer
            funType.returnType = malloc(sizeof(SolsType));
            if (funType.returnType == NULL) {
                freeSolsType(&funType);
                freeSolsType(&retType.as.success);
                return Error(SolsType, charptr, "Couldn't allocate memory (in parseType() function)");
            }
            *funType.returnType = retType.as.success;

            return Success(SolsType, charptr, funType);
        }

        if (strcmp(token->as.idName, "object") == 0 || strcmp(token->as.idName, "template") == 0) {
            bool isTemplate = strcmp(token->as.idName, "template") == 0;
            (*index)++; // skip object/template
            if (*index >= in->count || in->at[*index].type != STT_OPEN_PAREN) {
                return Error(SolsType, charptr, "Expected '(' after object/template in type signature");
            }
            (*index)++; // skip (

            ResultType(SolsType, charptr) complexTypeRes = createSolsType(isTemplate ? STT_TEMPLATE : STT_OBJECT);
            if (complexTypeRes.error) return complexTypeRes;
            SolsType complexType = complexTypeRes.as.success;

            if (*index < in->count && in->at[*index].type != STT_CLOSE_PAREN) {
                for (;;) {
                    ResultType(SolsType, charptr) fieldType = parseType(in, index);
                    if (fieldType.error) {
                        freeSolsType(&complexType);
                        return fieldType;
                    }
                    
                    char* fieldName = NULL;
                    if (*index < in->count && in->at[*index].type == STT_IDENTIFIER) {
                        fieldName = in->at[*index].as.idName;
                        (*index)++;
                    }

                    addChildToSolsType(&complexType, fieldType.as.success, fieldName);
                    freeSolsType(&fieldType.as.success);

                    if (*index < in->count && in->at[*index].type == STT_COMMA) {
                        (*index)++; // skip comma
                    } else {
                        break;
                    }
                }
            }

            if (*index >= in->count || in->at[*index].type != STT_CLOSE_PAREN) {
                freeSolsType(&complexType);
                return Error(SolsType, charptr, "Expected ')' in type signature");
            }
            (*index)++; // skip )
            return Success(SolsType, charptr, complexType);
        }
        
        // Handle user-defined types (as identifiers)
        // For now, let's just create an OBJECT type with identifierType set
        ResultType(SolsType, charptr) userTypeRes = createSolsType(STT_OBJECT);
        if (userTypeRes.error) return userTypeRes;
        SolsType userType = userTypeRes.as.success;
        userType.identifierType = malloc(strlen(token->as.idName) + 1);
        if (userType.identifierType == NULL) {
            freeSolsType(&userType);
            return Error(SolsType, charptr, "Couldn't allocate memory (in parseType() function)");
        }
        strcpy(userType.identifierType, token->as.idName);
        (*index)++;
        return Success(SolsType, charptr, userType);
    }

    return Error(SolsType, charptr, "Unexpected token while parsing type");
}

ResultType(SolsTokens, charptr) addTypeInfo(SolsTokens* in) {
    ResultType(SolsTokens, charptr) tokensres = createSolsTokens();
    if (tokensres.error) {
        return tokensres;
    }
    SolsTokens tokens = tokensres.as.success;

    for (size_t i = 0; i < in->count; ) {
        if (in->at[i].type == STT_IDENTIFIER && 
            (strcmp(in->at[i].as.idName, "fun") == 0 || 
             strcmp(in->at[i].as.idName, "object") == 0 || 
             strcmp(in->at[i].as.idName, "template") == 0)) {
            size_t startIndex = i;
            ResultType(SolsType, charptr) typeRes = parseType(in, &i);
            if (typeRes.error) {
                // For now, return error
                return Error(SolsTokens, charptr, typeRes.as.error);
            }
            
            ResultType(SolsToken, charptr) tokenRes = createSolsToken(STT_TYPE, typeRes.as.success);
            if (tokenRes.error) {
                freeSolsType(&typeRes.as.success);
                return Error(SolsTokens, charptr, tokenRes.as.error);
            }
            
            // Add line info from original token
            tokenRes.as.success.line.num = in->at[startIndex].line.num;
            if (in->at[startIndex].line.content) {
                tokenRes.as.success.line.content = malloc(strlen(in->at[startIndex].line.content) + 1);
                if (tokenRes.as.success.line.content) {
                    strcpy(tokenRes.as.success.line.content, in->at[startIndex].line.content);
                }
            } else {
                tokenRes.as.success.line.content = NULL;
            }
            
            addTokenToSolsTokens(&tokens, tokenRes.as.success);
            // SolsToken now owns typeRes.as.success and its buffers.
        } else {
            // Need to deep copy the token because addTokenToSolsTokens just copies the struct
            // and freeSolsToken will free buffers.
            // Wait, if we use the same tokens, it's fine.
            // But 'in' tokens might be freed later.
            // Actually, we are creating a *new* SolsTokens.
            // So we should probably copy the token properly.
            
            SolsToken original = in->at[i];
            SolsToken copy = {0};
            copy.type = original.type;
            copy.line.num = original.line.num;
            if (original.line.content) {
                copy.line.content = malloc(strlen(original.line.content) + 1);
                if (copy.line.content) strcpy(copy.line.content, original.line.content);
            }

            switch (original.type) {
                case STT_IDENTIFIER:
                    copy.as.idName = malloc(strlen(original.as.idName) + 1);
                    if (copy.as.idName) strcpy(copy.as.idName, original.as.idName);
                    break;
                case STT_KW_GROUND:
                    copy.as.inlineGround = malloc(strlen(original.as.inlineGround) + 1);
                    if (copy.as.inlineGround) strcpy(copy.as.inlineGround, original.as.inlineGround);
                    break;
                case STT_LITERAL:
                    // Literals also need deep copy?
                    // SolsLiteral has stringv.
                    if (original.as.literal.type == SLT_STRING) {
                        copy.as.literal.type = SLT_STRING;
                        copy.as.literal.as.stringv = malloc(strlen(original.as.literal.as.stringv) + 1);
                        if (copy.as.literal.as.stringv) strcpy(copy.as.literal.as.stringv, original.as.literal.as.stringv);
                    } else {
                        copy.as.literal = original.as.literal;
                    }
                    break;
                case STT_TYPE: {
                    ResultType(SolsType, charptr) copiedType = copySolsType(&original.as.type);
                    if (!copiedType.error) {
                        copy.as.type = copiedType.as.success;
                    }
                    break;
                }
                default:
                    copy.as = original.as;
                    break;
            }
            addTokenToSolsTokens(&tokens, copy);
            i++;
        }
    }

    return Success(SolsTokens, charptr, tokens);
}
