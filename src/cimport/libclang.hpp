// libclang, which is loaded when the first header is read. So gijk also runs where it is not installed.
#pragma once

#include <clang-c/Index.h>

namespace gijk {

// The functions that gijk uses, without the "clang_" in front.
#define GIJK_LIBCLANG(X) \
    X(Cursor_Evaluate) \
    X(Cursor_getArgument) \
    X(Cursor_getNumArguments) \
    X(Cursor_isAnonymous) \
    X(Cursor_isAnonymousRecordDecl) \
    X(Cursor_isBitField) \
    X(Cursor_isMacroFunctionLike) \
    X(Cursor_isNull) \
    X(EvalResult_dispose) \
    X(EvalResult_getAsDouble) \
    X(EvalResult_getAsLongLong) \
    X(EvalResult_getAsStr) \
    X(EvalResult_getAsUnsigned) \
    X(EvalResult_getKind) \
    X(EvalResult_isUnsignedInt) \
    X(Type_getSizeOf) \
    X(createIndex) \
    X(disposeDiagnostic) \
    X(disposeIndex) \
    X(disposeString) \
    X(disposeTokens) \
    X(disposeTranslationUnit) \
    X(equalTypes) \
    X(getArgType) \
    X(getArrayElementType) \
    X(getArraySize) \
    X(getCString) \
    X(getCanonicalType) \
    X(getCursorDefinition) \
    X(getCursorExtent) \
    X(getCursorKind) \
    X(getCursorLocation) \
    X(getCursorSpelling) \
    X(getCursorType) \
    X(getCursorUSR) \
    X(getDiagnostic) \
    X(getDiagnosticLocation) \
    X(getDiagnosticSeverity) \
    X(getDiagnosticSpelling) \
    X(getEnumConstantDeclUnsignedValue) \
    X(getEnumConstantDeclValue) \
    X(getEnumDeclIntegerType) \
    X(getExpansionLocation) \
    X(getFileName) \
    X(getIncludedFile) \
    X(getNumDiagnostics) \
    X(getPointeeType) \
    X(getResultType) \
    X(getTokenSpelling) \
    X(getTranslationUnitCursor) \
    X(getTypeDeclaration) \
    X(getTypeSpelling) \
    X(getTypedefDeclUnderlyingType) \
    X(getUnqualifiedType) \
    X(isConstQualifiedType) \
    X(isCursorDefinition) \
    X(isFunctionTypeVariadic) \
    X(parseTranslationUnit2) \
    X(tokenize) \
    X(visitChildren)

struct Libclang {
    bool found = false;
#define X(name) decltype(&::clang_##name) name = nullptr;
    GIJK_LIBCLANG(X)
#undef X
};

// Loaded once. It looks at the place in the variable GIJK_LIBCLANG first, and then where each system keeps it.
const Libclang& lib();

} // namespace gijk
