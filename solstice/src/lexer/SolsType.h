#ifndef SOLSTYPE_H
#define SOLSTYPE_H

#include <stdlib.h>
#include <groundvm.h>

#include "../include/error.h"
#include "../include/nothing.h"

typedef enum SolsTypeType {
    STT_INT, STT_STRING, STT_DOUBLE, STT_BOOL, STT_CHAR, STT_FUN, STT_TEMPLATE, STT_OBJECT, STT_UNKNOWN, STT_GENERIC, STT_NONE
} SolsTypeType;

// Definition of charptr for Result() and ResultType() macros
typedef char* charptr;

struct SolsTypeField;
struct SolsNode; // for generic struct

// Holds type information for a struct, object or function.
// Say, for example, your type signature looks like this:
//    object(string x, fun(int) y)
// This is stored like this:
//    SolsType {
//        type: STT_OBJECT
//        children: [
//            {
//                type: {
//                    type: STT_STRING
//                }
//                name: "x"
//            }
//            {
//                type: {
//                    type: STT_FUN
//                    children: [
//                        {
//                            type: {
//                                type: STT_INT
//                            }
//                        }
//                    ]
//                }
//                name: "y"
//            }
//        ]
//    }
//
//    (Sorry for the long explaination, but it's worth it so you know how the type system works.)
//
typedef struct SolsType {
    SolsTypeType type;

    // For use when type is identified with a name
    char* identifierType;

    // If type is identified with a name, record whether we have found the actual type
    bool typeIsKnown;

    // If using anonymous struct, record whether we need to generate a Ground struct
    bool needsGroundStruct;

    // For use in functions
    struct SolsType* returnType;

    // For use by fun, template, object
    struct {
        struct SolsTypeField* at;
        size_t count;
        size_t capacity;
    } children;

    // For use in generics
    struct {
        struct SolsType* at;
        size_t count;
        size_t capacity;
    } genericChildren;

    struct {
        bool isPrivate;
        bool isProtected;
        bool isEnum;
        bool isGenericField;
        bool isGenericStruct;

        // For use by generic struct
        // We will codegen this where required
        struct SolsNode* genericStructNode;
    } metadata;
} SolsType;

// Assists with holding child types in the SolsType struct.
typedef struct SolsTypeField {
    SolsType type;
    char* name;
} SolsTypeField;


Result(SolsType, charptr);

// Creates a SolsType, with the provided type type.
// Use the "addChildToSolsType()" function to add children, in case this type has children.
// Returns:
//    Success: The constructed SolsType
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(SolsType, charptr) createSolsType(SolsTypeType in);

// Creates a SolsType which is identified by a name.
// The type details are not known yet, so the type is marked as unknown.
ResultType(SolsType, charptr) createIdentifiedSolsType(char* in);

Result(Nothing, charptr);

// Adds a child SolsType to a given SolsType.
// Returns:
//    Success: Nothing
//    Failure: char* detailing what went wrong (usually memory failure)
ResultType(Nothing, charptr) addChildToSolsType(SolsType* type, SolsType child, const char* name);

// Makes a deep copy of a SolsType.
ResultType(SolsType, charptr) copySolsType(SolsType* type);

Result(GroundArg, charptr);

struct SolsScope;

// Represents a SolsType as a GroundArg (in typeref form)
ResultType(GroundArg, charptr) createGroundArgFromSolsType(SolsType* type, struct SolsScope* scope);

// Frees a SolsType
void freeSolsType(SolsType* type);

// Compares two SolsTypes
bool compareTypes(SolsType* left, SolsType* right);

// Finds the type of a struct member. Errors if the member is not found.
ResultType(SolsType, charptr) findStructMemberType(SolsType* type, char* member);

// Adds a generic argument to a SolsType.
// If you have
//      MyStruct[int, string]
// you would add SolsType(STT_INT) and SolsType(STT_STRING) to the
// SolsType for `MyStruct` using this function.
ResultType(Nothing, charptr) addGenericFieldToType(SolsType* type, SolsType field);

void printSolsType(SolsType* type);

#endif
