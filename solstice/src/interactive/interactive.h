#ifndef INTERACTIVE_H
#define INTERACTIVE_H

#include <stdlib.h>

// Callback functions are of the form
// int callback(int argc, char** argv, void* ctx)

typedef struct InteractiveCallback {
    int (*function)(size_t, char**, void*);
    char* name;
} InteractiveCallback;

typedef struct Interactive {
    struct {
        InteractiveCallback* at;
        size_t size;
        size_t capacity;
    } callbacks;
} Interactive;

Interactive createInteractive();
void addCallback(Interactive* interactive, int (*function)(size_t, char**, void*), char* name);
void runInteractive(Interactive* interactive, void* ctx);

#endif
