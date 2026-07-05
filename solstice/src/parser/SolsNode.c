#include "SolsNode.h"

#include <stdarg.h>
#include <stdio.h>

#include "../include/error.h"
#include "../lexer/SolsLiteral.h"
#include "../lexer/SolsType.h"

ResultType(SolsNode, charptr) createSolsNode(SolsNodeType type, ...) {
    va_list args;
    va_start(args, type);

    SolsNode node = {
        .type = type,
        .children.capacity = 32,
        .children.count = 0,
        .children.at = malloc(sizeof(SolsNode) * 32),
        .accessArg = {
            .type = VALUE,
            .value.value.type = NONE
        }
    };

    if (node.children.at == NULL) {
        return Error(SolsNode, charptr, "Failed to allocate memory for children (in createSolsNode() function)");
    }

    switch (type) {
        case SNT_LITERAL: {
            node.as.literal = va_arg(args, SolsLiteral);
            break;
        }
        case SNT_TYPE: {
            node.as.type = va_arg(args, SolsType);
            break;
        }
        case SNT_IDENTIFIER: {
            node.as.idName = va_arg(args, char*);
            break;
        }
        case SNT_GROUND: {
            node.as.inlineGround = va_arg(args, char*);
            break;
        }
        default: break;
    }

    va_end(args);
    return Success(SolsNode, charptr, node);
}

ResultType(Nothing, charptr) addChildToSolsNode(SolsNode* parent, SolsNode child) {
    if (parent->children.count + 1 >= parent->children.capacity) {
        parent->children.capacity *= 2;
        SolsNode* tmp = realloc(parent->children.at, sizeof(SolsNode) * parent->children.capacity);
        if (tmp == NULL) {
            return Error(Nothing, charptr, "Failed to increase memory for children (in addChildToSolsNode() function)");
        }
        parent->children.at = tmp;
    }
    parent->children.at[parent->children.count] = deepCopySolsNode(child);
    parent->children.count++;
    return Success(Nothing, charptr, {});
}

SolsNode deepCopySolsNode(SolsNode node) {
    SolsNode copy = node;
    copy.children.at = malloc(sizeof(SolsNode) * node.children.capacity);
    for (size_t i = 0; i < node.children.count; i++) {
        copy.children.at[i] = deepCopySolsNode(node.children.at[i]);
    }
    return copy;
}

void printSolsNodeType(SolsNodeType type) {
    switch (type) {
        case SNT_IDENTIFIER:
            printf("Identifier");
            break;
        case SNT_LITERAL:
            printf("Literal");
            break;
        case SNT_TYPE:
            printf("Type");
            break;
        case SNT_CODE_BLOCK:
            printf("Code Block");
            break;
        case SNT_OP_ADD:
            printf("+");
            break;
        case SNT_OP_SUB:
            printf("-");
            break;
        case SNT_OP_MUL:
            printf("*");
            break;
        case SNT_OP_DIV:
            printf("/");
            break;
        case SNT_OP_ADDTO:
            printf("+=");
            break;
        case SNT_OP_SUBTO:
            printf("-=");
            break;
        case SNT_OP_MULTO:
            printf("*=");
            break;
        case SNT_OP_DIVTO:
            printf("/=");
            break;
        case SNT_OP_INCREMENT:
            printf("++");
            break;
        case SNT_OP_DECREMENT:
            printf("--");
            break;
        case SNT_OP_SET:
            printf("=");
            break;
        case SNT_OP_GREATER:
            printf(">");
            break;
        case SNT_OP_LESSER:
            printf("<");
            break;
        case SNT_OP_EQUAL:
            printf("==");
            break;
        case SNT_OP_INEQUAL:
            printf("!=");
            break;
        case SNT_OP_EQGREATER:
            printf(">=");
            break;
        case SNT_OP_EQLESSER:
            printf("<=");
            break;
        case SNT_DEF:
            printf("def");
            break;
        case SNT_LAMBDA:
            printf("lambda");
            break;
        case SNT_FUNCTION_CALL:
            printf("Function call");
            break;
        case SNT_RETURN:
            printf("return");
            break;
        case SNT_SET_PRIVATE:
            printf("Private =");
            break;
        case SNT_SET_PROTECTED:
            printf("Protected =");
            break;
        case SNT_DEF_PRIVATE:
            printf("Private def");
            break;
        case SNT_DEF_PROTECTED:
            printf("Protected def");
            break;
        case SNT_USE:
            printf("use");
            break;
        case SNT_LOCAL_USE:
            printf("Local use");
            break;
        case SNT_STRUCT:
            printf("struct");
            break;
        case SNT_ENUM:
            printf("enum");
            break;
        case SNT_CONSTRUCTOR:
            printf("constructor");
            break;
        case SNT_DESTRUCTOR:
            printf("destructor");
            break;
        case SNT_DUPLICATOR:
            printf("duplicator");
            break;
        case SNT_STRUCT_AS:
            printf("struct as");
            break;
        case SNT_AS:
            printf("as");
            break;
        case SNT_SIZE_OF:
            printf("sizeof");
            break;
        case SNT_PUTS:
            printf("puts");
            break;
        case SNT_IF:
            printf("if");
            break;
        case SNT_WHILE:
            printf("while");
            break;
        case SNT_NEW:
            printf("new");
            break;
        case SNT_GROUND:
            printf("ground");
            break;
        case SNT_ROOT:
            printf("Root node");
            break;
        case SNT_EXPR_IN_PAREN:
            printf("Parenthases");
            break;
        case SNT_DOT:
            printf(".");
            break;
        case SNT_GENERIC:
            printf("Generic");
            break;
        case SNT_GENERIC_INIT:
            printf("Generic init");
            break;
        case SNT_PRAGMA:
            printf("pragma");
            break;
    }
}

void printSolsNode(SolsNode* node) {

    printf("Node (\nNodeType: ");
    printSolsNodeType(node->type);
    printf("\n");
    printf("Line: num: %zu, content: %s",node->line.num, node->line.content);

    switch (node->type) {
        case SNT_IDENTIFIER: {
            printf("\nIdentifier name: '%s'", node->as.idName);
            break;
        }
        case SNT_GROUND: {
            printf("\nInline Ground: '%s'", node->as.inlineGround);
            break;
        }
        case SNT_LITERAL: {
            printf("\nLiteral: ");
            printSolsLiteral(&node->as.literal);
            break;
        }
        case SNT_TYPE: {
            printf("\nType: ");
            printSolsType(&node->as.type);
            break;
        }
    }
    printf("\nChildren count: %zu", node->children.count);
    if (node->children.count > 0) {
        printf("\nChildren: (\n");
        for (size_t i = 0; i < node->children.count; i++) {
            printSolsNode(&node->children.at[i]);
        }
        printf("\n)");
    }

    printf("\n)\n");

}
