//
//  type_print.c
//  c_compiler
//

#include "type_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include <ctype.h>

#include <assert.h>
#include "ast.h"
#include "compiler.h"
#include "reflection.h"
#include "concepts.h"
#include "constexpr.h"
#include "dstring.h"
#include "expr_evaluator.h"
#include "expr_parser.h"
#include "expr_semantics.h"
#include "statement_semantics.h"
#include "statement_parser.h"
#include "symbol_table.h"
#include "syntax.h"
#include "semantics.h"
#include "errors.h"
#include "debug.h"
#include "rtti.h"
#include "set.h"

// Mapping of type to its name.
static struct {
  Type type;
  const char* name;
} type_names[] = {
    {kTypeChar, "char"},          {kTypeChar8, "char8_t"},
    {kTypeChar16, "char16_t"},    {kTypeChar32, "char32_t"},
    {kTypeShort, "short"},
    {kTypeLong, "long"},          {kTypeLongLong, "long long"},
    {kTypeInt128, "__int128"},    {kTypeWchar, "wchar_t"},
    {kTypeInt, "int"},            {kTypeFloat, "float"},
    {kTypeFloat32, "std::float32_t"},
    {kTypeDouble, "double"},      {kTypeFloat64, "std::float64_t"},
    {kTypeLongDouble, "long double"},
    {kTypeStruct, "struct"},      {kTypeUnion, "union"},
    {kTypeVoid, "void"},          {kTypeBool, "bool"},
    {kTypeEnum, "enum"},          {kTypeNullPointer, "std::nullptr_t"},
    {kTypeBitInt, "_BitInt"},
    {kTypeReflection, "std::meta::info"},
    {kTypeImplicit, ""},
};

void TypeToString(Type type, String* result) {
  if (type == kTypeNullPointer && !CompilerIsCXX()) {
    StringAppend(result, "nullptr_t");
    return;
  }
  if ((type & kTypeComplex) != 0) {
    if ((type & kTypeLongDouble) != 0 ||
        ((type & (kTypeLong | kTypeDouble)) ==
         (kTypeLong | kTypeDouble))) {
      StringAppend(result, "long double _Complex");
    } else if ((type & kTypeFloat) != 0) {
      StringAppend(result, "float _Complex");
    } else {
      StringAppend(result, "double _Complex");
    }
    return;
  }
  const char* separator = "";
  if ((type & kTypeSigned) != 0) {
    StringAppend(result, "signed");
    separator = " ";
  }
  if ((type & kTypeUnsigned) != 0) {
    StringAppend(result, separator);
    StringAppend(result, "unsigned");
    separator = " ";
  }
  for (int i = 0; type_names[i].type != kTypeImplicit; i++) {
    if ((type & type_names[i].type) != 0) {
      StringAppend(result, separator);
      StringAppend(result, type_names[i].name);
      separator = " ";
    }
  }
}

// Converts qualifiers to string and appends them to result.
void QualifiersToString(Qualifiers quals, String* result) {
  const char* separator = "";
  if ((quals & kQualConst) != 0) {
    StringAppend(result, "const");
    separator = " ";
  }
  if ((quals & kQualVolatile) != 0) {
    StringAppend(result, separator);
    StringAppend(result, "volatile");
    separator = " ";
  }
  if ((quals & kQualRestrict) != 0) {
    StringAppend(result, separator);
    StringAppend(result, "restrict");
    separator = " ";
  }
  if ((quals & kQualAtomic) != 0) {
    StringAppend(result, separator);
    StringAppend(result, "_Atomic");
  }
}

// Prints a type record to standard output.
// This is very verbose output, intended for debugging to display
// all the information needed.  The 'with_function_body' parameter
// says whether the function body (the statements) are also printed.
void TypeRecordPrintDetails(TypeRecord* record, bool with_function_body, FILE* fp) {
  String str = {0};
  bool print_newline = false;

  while (record != NULL) {
    StringClear(&str);
    if (record->declarator == kDeclPointer) {
      fprintf(fp, "pointer to ");
    } else if (record->declarator == kDeclReference) {
      fprintf(fp, "reference to ");
    } else if (record->declarator == kDeclRValueReference) {
      fprintf(fp, "rvalue reference to ");
    }
    QualifiersToString(GetQualifiers(record), &str);
    if (GetQualifiers(record) != 0) {
      StringAppend(&str, " ");
    }
    Type printable_type = record->type;
    if (CompilerIsCXX()) {
      printable_type &= ~kTypeStruct;
    }
    if (TypeIsBitInt(record) && !TypeIsEnum(record)) {
      if (TypeIsUnsigned(record)) {
        StringAppend(&str, "unsigned ");
      }
      StringPrintf(&str, "_BitInt(%d)", record->bit_width);
    } else {
      TypeToString(printable_type, &str);
    }
    if (TypeIsStructOrUnion(record) && record->info.struct_info != NULL &&
        record->info.struct_info->tag_name != NULL) {
      if (printable_type != kTypeImplicit) {
        StringAppend(&str, " ");
      }
      StringAppendString(&str, record->info.struct_info->tag_name);
    }
    fprintf(fp, "%s", str.value);

    if (record->declarator == kDeclArray) {
      if (record->info.array.is_dependent_bound) {
        fprintf(fp, " template-dependent array ");
      } else if (record->info.array.is_vla) {
        fprintf(fp, " variable length array ");
      } else {
        fprintf(fp, " array of size %d ", record->info.array.size.fixed);
      }
    } else if (record->declarator == kDeclFunction) {
      fprintf(fp, " function (");
      const char* sep = "";
      size_t nformals = record->info.function.prototype.length;
      for (size_t i = 0; i < nformals; i++) {
        Symbol* formal = (Symbol*)record->info.function.prototype.value.p[i];
        fprintf(fp, "%s", sep);
        sep = ", ";
        SymbolPrint(formal, fp);
      }
      if (record->info.function.varargs) {
        fprintf(fp, "%s...", sep);
      }
      if (with_function_body) {
        fprintf(fp, ") {");
        CompoundStatementASTNode* body = (CompoundStatementASTNode*)
              record->info.function.body;
        size_t num_statements = body->statements->length;
        if (num_statements > 0) {
          fprintf(fp, "\n");
          print_newline = true;
        }
        for (size_t i = 0; i < num_statements; i++) {
          ASTNode* stmt = (ASTNode*)body->statements->value.p[i];
          ASTNodePrintTree(stmt, 2, fp);
        }
        fprintf(fp, "} returning ");
      } else {
        fprintf(fp, ") returning ");
      }
    }
    record = record->next;
  }
  if (print_newline) {
    fprintf(fp, "\n");
  }
  StringDestruct(&str);
}

// Basic type record printer without function body.  Also pretty verbose.
void TypeRecordPrint(TypeRecord* record, FILE* fp) {
  TypeRecordPrintDetails(record, false, fp);
}

static void AppendReadableTypeName(String* result, String* name) {
  if (name == NULL) {
    return;
  }
  for (size_t i = 0; i < name->length && name->value[i] != '\0';) {
    if (i + 4 < name->length && name->value[i] == '$' &&
        name->value[i + 1] == 'S' && name->value[i + 2] == '0' &&
        name->value[i + 3] == 'x' &&
        isxdigit((unsigned char)name->value[i + 4])) {
      i += 4;
      while (i < name->length &&
             isxdigit((unsigned char)name->value[i])) {
        i++;
      }
      continue;
    }
    if (i + 2 < name->length && name->value[i] == '$' &&
        (name->value[i + 1] == 'T' || name->value[i + 1] == 'N') &&
        isdigit((unsigned char)name->value[i + 2])) {
      i++;
      continue;
    }
    // `$nested<id>$I<char>` tags a member class template's specialization.
    if (strncmp(name->value + i, "$nested", 7) == 0) {
      size_t j = i + 7;
      while (j < name->length && isdigit((unsigned char)name->value[j])) {
        j++;
      }
      if (j > i + 7 && j < name->length && name->value[j] == '$') {
        i = j + 1;
        continue;
      }
    }
    StringAppendChar(result, name->value[i++]);
  }
}

static bool StructHasReadableName(Struct* str) {
  return str != NULL && str->tag_name != NULL &&
         str->tag_name->value[0] != '<' &&
         (str->tag_symbol == NULL || !str->tag_symbol->flags.invented);
}

// A named class with the named classes it is nested in, as `O<int>::I<char>`.
static void AppendReadableClassName(String* result, Struct* str) {
  if (StructHasReadableName(str) &&
      StructHasReadableName(str->lexical_parent)) {
    AppendReadableClassName(result, str->lexical_parent);
    StringAppend(result, "::");
  }
  AppendReadableTypeName(result, str->tag_name);
}

static String* TemplateParameterDisplayName(const Vector* parameters,
                                            int index) {
  if (parameters == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < parameters->length; i++) {
    TemplateParameter* parameter = parameters->value.p[i];
    if (parameter != NULL && parameter->index == index &&
        parameter->name.length != 0) {
      return &parameter->name;
    }
  }
  return NULL;
}

static void PackIndexExpressionToString(ASTNode* expr, String* result) {
  if (expr == NULL) {
    StringAppend(result, "?");
  } else if (ASTNodeIsIntConstant(expr)) {
    StringPrintf(result, "%lld", (long long)ASTNodeConstantValue(expr));
  } else if (expr->op == AST_OP(identifier) &&
             ((IdentifierASTNode*)expr)->symbol != NULL) {
    StringAppendString(result, &((IdentifierASTNode*)expr)->symbol->name);
  } else {
    StringAppend(result, "<dependent>");
  }
}

static void TypeRecordToStringWithTemplateParameters(TypeRecord* type,
                                                     const Vector* parameters,
                                                     String* result) {
  if (type == NULL) {
    StringAppend(result, "<invalid>");
    return;
  }
  switch (type->declarator) {
    case kDeclPrimitive:
      if (TypeIsUnknown(type) && type->template_parameter_index >= 0) {
        QualifiersToString(GetQualifiers(type), result);
        if (GetQualifiers(type) != 0) {
          StringAppend(result, " ");
        }
        String* parameter_name = TemplateParameterDisplayName(
            parameters, type->template_parameter_index);
        if (parameter_name != NULL) {
          StringAppendString(result, parameter_name);
        } else if (TypeDependentOf(type)->template_parameter_name != NULL &&
                   TypeDependentOf(type)->template_parameter_name->length !=
                       0) {
          StringAppendString(result,
                             TypeDependentOf(type)->template_parameter_name);
        } else {
          StringPrintf(result, "T%d", type->template_parameter_index);
        }
        if (type->is_pack_index) {
          StringAppend(result, "...[");
          PackIndexExpressionToString(TypeDependentOf(type)->pack_index_expr,
                                      result);
          StringAppend(result, "]");
        }
        if (TypeDependentOf(type)->dependent_member_name != NULL) {
          StringAppend(result, "::");
          StringAppendString(result,
                             TypeDependentOf(type)->dependent_member_name);
        }
        break;
      }
      QualifiersToString(GetQualifiers(type), result);
      if (GetQualifiers(type) != 0) {
        StringAppend(result, " ");
      }
      Type printable_type = type->type;
      if (CompilerIsCXX()) {
        printable_type &= ~kTypeStruct;
      }
      if (TypeIsBitInt(type) && !TypeIsEnum(type)) {
        if (TypeIsUnsigned(type)) {
          StringAppend(result, "unsigned ");
        }
        StringPrintf(result, "_BitInt(%d)", type->bit_width);
      } else {
        TypeToString(printable_type, result);
      }
      if (TypeIsStructOrUnion(type) && !TypeIsComplex(type)) {
        if (printable_type != kTypeImplicit) {
          StringAppend(result, " ");
        }
        if (type->info.struct_info != NULL &&
            type->info.struct_info->tag_name != NULL) {
          AppendReadableClassName(result, type->info.struct_info);
        } else {
          StringAppend(result, "<invalid>");
        }
      } else if (TypeIsEnum(type)) {
        StringAppend(result, " ");
        if (type->info.enum_info != NULL &&
            type->info.enum_info->tag_name != NULL) {
          StringAppendString(result, type->info.enum_info->tag_name);
        } else {
          StringAppend(result, "<invalid>");
        }
      }
      break;

    case kDeclPointer:
      TypeRecordToStringWithTemplateParameters(type->next, parameters, result);
      if (type->next != NULL &&
          (type->next->declarator == kDeclArray ||
           type->next->declarator == kDeclFunction)) {
        StringAppend(result, "(*");
        if (GetQualifiers(type) != 0) {
          StringAppend(result, " ");
        }
        QualifiersToString(GetQualifiers(type), result);
        StringAppendChar(result, ')');
      } else {
        StringAppendChar(result, '*');
        if (GetQualifiers(type) != 0) {
          StringAppend(result, " ");
        }
        QualifiersToString(GetQualifiers(type), result);
      }
      break;

    case kDeclMemberPointer:
      if (type->info.struct_info != NULL &&
          type->info.struct_info->tag_name != NULL) {
        AppendReadableClassName(result, type->info.struct_info);
      } else {
        StringAppend(result, "<class>");
      }
      StringAppend(result, "::*");
      if (type->next != NULL) {
        if (type->next->declarator == kDeclFunction) {
          StringAppendChar(result, '(');
          TypeRecordToStringWithTemplateParameters(type->next, parameters,
                                                   result);
          StringAppendChar(result, ')');
        } else {
          StringAppend(result, " ");
          TypeRecordToStringWithTemplateParameters(type->next, parameters,
                                                   result);
        }
      }
      break;

    case kDeclReference:
    case kDeclRValueReference:
      TypeRecordToStringWithTemplateParameters(type->next, parameters, result);
      StringAppend(result,
                   type->declarator == kDeclRValueReference ? "&&" : "&");
      break;

    case kDeclArray:
      TypeRecordToStringWithTemplateParameters(type->next, parameters, result);
      if (type->info.array.is_dependent_bound) {
        StringAppend(result, "[$dependent]");
      } else if (type->info.array.is_vla) {
        // The bound of a variable length array is an expression, and the pointer
        // to it shares storage with the fixed size, so there is no number to
        // print here.  "[*]" is how C spells such a bound in a prototype.
        StringAppend(result, "[*]");
      } else {
        StringPrintf(result, "[%d]", type->info.array.size.fixed);
      }
      break;

    case kDeclVector:
      TypeRecordToStringWithTemplateParameters(type->next, parameters, result);
      StringPrintf(result, " __attribute__((vector_size(%d)))", type->size);
      break;

    case kDeclFunction: {
      TypeRecordToStringWithTemplateParameters(type->next, parameters, result);
      StringAppendChar(result, '(');
      const char* sep = "";
      size_t nformals = type->info.function.prototype.length;
      for (size_t i = 0; i < nformals; i++) {
        Symbol* formal = (Symbol*)type->info.function.prototype.value.p[i];
        StringAppend(result, sep);
        TypeRecordToStringWithTemplateParameters(formal->type, parameters,
                                                 result);
        sep = ",";
      }
      StringAppendChar(result, ')');
      break;
    }
  }
}

// Convert a type record to a string in C syntax.  Not verbose.
void TypeRecordToString(TypeRecord* type, String* result) {
  TypeRecordToStringWithTemplateParameters(type, NULL, result);
}

static bool FunctionFormalIsImplicitThis(TypeRecord* func, size_t index) {
  if (func == NULL || index >= func->info.function.prototype.length) {
    return false;
  }
  Symbol* formal = func->info.function.prototype.value.p[index];
  return formal != NULL && StringEqual(&formal->name, "this");
}

static void TrimTrailingSpaces(String* out) {
  while (out->length > 0 && out->value[out->length - 1] == ' ') {
    out->value[--out->length] = '\0';
  }
}

static void AppendFunctionDisplayName(TypeRecord* func, String* out) {
  Symbol* symbol = func != NULL ? func->info.function.symbol : NULL;
  if (symbol == NULL) {
    return;
  }
  Struct* owner = func->info.function.cxx_member_owner;
  Namespace* ns = symbol->namespace_;
  if (ns == NULL && owner != NULL && owner->tag_symbol != NULL) {
    ns = owner->tag_symbol->namespace_;
  }
  if (ns != NULL && ns != compiler->global_namespace &&
      ns->qualified_name.length != 0) {
    StringAppendString(out, &ns->qualified_name);
    StringAppend(out, "::");
  }
  if (owner != NULL && owner->tag_name != NULL) {
    StringAppendString(out, owner->tag_name);
    StringAppend(out, "::");
  }
  if (func->info.function.is_constructor && owner != NULL &&
      owner->tag_name != NULL) {
    StringAppendString(out, owner->tag_name);
  } else if (func->info.function.is_destructor && owner != NULL &&
             owner->tag_name != NULL) {
    StringAppendChar(out, '~');
    StringAppendString(out, owner->tag_name);
  } else {
    StringAppendString(out, &symbol->name);
  }
}

static void AppendFunctionParameterList(TypeRecord* func, String* out) {
  StringAppendChar(out, '(');
  const char* sep = "";
  bool wrote_parameter = false;
  size_t start = FunctionFormalIsImplicitThis(func, 0) ? 1 : 0;
  for (size_t i = start; i < func->info.function.prototype.length; i++) {
    Symbol* formal = func->info.function.prototype.value.p[i];
    if (formal == NULL) {
      continue;
    }
    StringAppend(out, sep);
    if (i == 0 && func->info.function.has_explicit_object_parameter) {
      StringAppend(out, "this ");
    }
    TypeRecordToStringWithTemplateParameters(
        formal->type,
        &FunctionExtraOf(&func->info.function)->template_parameters, out);
    sep = ", ";
    wrote_parameter = true;
  }
  if (!wrote_parameter) {
    StringAppend(out, "void");
  }
  StringAppendChar(out, ')');
}

void TypeRecordFunctionPrettyName(TypeRecord* func, String* result) {
  if (func == NULL || !TypeIsFunction(func) ||
      func->info.function.symbol == NULL) {
    return;
  }
  if (!func->info.function.is_constructor &&
      !func->info.function.is_destructor) {
    TypeRecordToStringWithTemplateParameters(
        func->next, &FunctionExtraOf(&func->info.function)->template_parameters,
        result);
    TrimTrailingSpaces(result);
    StringAppendChar(result, ' ');
  }
  AppendFunctionDisplayName(func, result);
  AppendFunctionParameterList(func, result);
  if (func->info.function.is_const_member) {
    StringAppend(result, " const");
  }
  if (func->info.function.is_volatile_member) {
    StringAppend(result, " volatile");
  }
  if (func->info.function.ref_qualifier == kCXXRefQualifierLValue) {
    StringAppend(result, " &");
  } else if (func->info.function.ref_qualifier == kCXXRefQualifierRValue) {
    StringAppend(result, " &&");
  }
}

void SymbolFunctionPrettyName(Symbol* symbol, String* result) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    if (symbol != NULL) {
      StringAppendString(result, &symbol->name);
    }
    return;
  }
  TypeRecordFunctionPrettyName(symbol->type, result);
}

void SymbolFunctionDiagnosticSuffix(Symbol* symbol, String* result) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    return;
  }
  String pretty;
  StringInit(&pretty, NULL);
  SymbolFunctionPrettyName(symbol, &pretty);
  if (pretty.length != 0 && !StringEqualString(&pretty, &symbol->name)) {
    StringAppend(result, " (");
    StringAppendString(result, &pretty);
    StringAppendChar(result, ')');
  }
  StringDestruct(&pretty);
}

void SymbolFunctionDiagnosticName(Symbol* symbol, String* result) {
  if (symbol == NULL) {
    StringAppend(result, "<unknown>");
    return;
  }
  StringAppendString(result, &symbol->name);
  SymbolFunctionDiagnosticSuffix(symbol, result);
}

static void TemplateArgumentToTemplateKeyString(TemplateArgument* argument,
                                                String* result) {
  if (argument == NULL) {
    StringAppend(result, "<null>");
    return;
  }
  if (argument->pack_arguments != NULL) {
    StringAppendChar(result, '[');
    for (size_t i = 0; i < argument->pack_arguments->length; i++) {
      if (i != 0) {
        StringAppendChar(result, ',');
      }
      TemplateArgumentToTemplateKeyString(
          argument->pack_arguments->value.p[i], result);
    }
    StringAppendChar(result, ']');
    return;
  }
  if (argument->kind == kTemplateParameterType) {
    if (argument->type != NULL) {
      TypeRecordToTemplateKeyString(argument->type, result);
    } else {
      StringPrintf(result, "$T%d", argument->template_parameter_index);
    }
  } else if (argument->kind == kTemplateParameterTemplate) {
    if (argument->template_parameter_index >= 0) {
      StringPrintf(result, "$TT%d", argument->template_parameter_index);
    } else if (TemplateArgumentExtraOf(argument)->template_symbol != NULL) {
      StringPrintf(result, "TT%d",
                   TemplateArgumentExtraOf(argument)->template_symbol->id);
    } else {
      StringAppend(result, "TT?");
    }
    if (TemplateArgumentExtraOf(argument)->pack_index_expr != NULL) {
      StringAppend(result, "...[");
      PackIndexExpressionToString(
          TemplateArgumentExtraOf(argument)->pack_index_expr, result);
      StringAppendChar(result, ']');
    }
  } else if (argument->template_parameter_index >= 0) {
    StringPrintf(result, "$N%d", argument->template_parameter_index);
  } else {
    if (argument->type != NULL) {
      TypeRecordToTemplateKeyString(argument->type, result);
      StringAppendChar(result, '=');
    }
    switch (TemplateArgumentConcreteValueKind(argument)) {
      case kTemplateValueIntegral:
        StringPrintf(result, "I%lld", (long long)argument->int_value);
        break;
      case kTemplateValueNull:
        StringAppend(result, "N");
        break;
      case kTemplateValuePointer:
        StringPrintf(
            result, "P%d+%lld",
            TemplateArgumentExtraOf(argument)->value_symbol != NULL
                ? TemplateArgumentExtraOf(argument)->value_symbol->id
                : -1,
            (long long)TemplateArgumentExtraOf(argument)->value_offset);
        break;
      case kTemplateValueMemberPointer:
        StringPrintf(
            result, "M%d:%lld:%lld:%d",
            TemplateArgumentExtraOf(argument)->value_symbol != NULL
                ? TemplateArgumentExtraOf(argument)->value_symbol->id
                : -1,
            (long long)TemplateArgumentExtraOf(argument)->value_offset,
            (long long)TemplateArgumentExtraOf(argument)->value_adjustment,
            TemplateArgumentExtraOf(argument)->member_function != NULL
                ? TemplateArgumentExtraOf(argument)->member_function->id
                : -1);
        break;
      case kTemplateValueReflection: {
        ReflectionValue* reflection =
            TemplateArgumentExtraOf(argument)->reflection_value;
        StringPrintf(result, "R%d:%d:%d:%d:%zu",
                     reflection != NULL ? (int)reflection->kind : -1,
                     reflection != NULL && reflection->reflected_type != NULL
                         ? reflection->reflected_type->id : -1,
                     reflection != NULL && reflection->symbol != NULL
                         ? reflection->symbol->id : -1,
                     reflection != NULL && reflection->member != NULL &&
                             reflection->member->symbol != NULL
                         ? reflection->member->symbol->id : -1,
                     reflection != NULL ? reflection->base_index : 0);
        break;
      }
      case kTemplateValueObject:
        StringAppend(result, "O");
        if (!ConstexprObjectInitializerTemplateKey(
                argument->type,
                TemplateArgumentExtraOf(argument)->object_initializer,
                result)) {
          StringAppend(result, "?");
        }
        break;
      case kTemplateValueNone:
        StringAppend(result, "?");
        break;
    }
  }
}

// Serialize the arguments of a dependent *member template* access (e.g. the
// `<T>` of `typename Alloc::template rebind_alloc<T>`) into a template key.
// These live in `dependent_member_template_arguments` (one argument vector per
// path component) and are otherwise invisible to the key, which would make
// `Traits<A>::rebind_alloc<X>` key identically for every `X` and collapse all
// such member-alias instantiations into whichever was formed first.
static void AppendDependentMemberTemplateArgsToKey(TypeRecord* type,
                                                   String* result) {
  if (TypeDependentOf(type)->dependent_member_template_arguments == NULL) {
    return;
  }
  for (size_t i = 0;
       i < TypeDependentOf(type)->dependent_member_template_arguments->length;
       i++) {
    Vector* component_args =
        TypeDependentOf(type)->dependent_member_template_arguments->value.p[i];
    if (component_args == NULL) {
      continue;
    }
    StringAppendChar(result, '<');
    for (size_t j = 0; j < component_args->length; j++) {
      if (j != 0) {
        StringAppendChar(result, ',');
      }
      TemplateArgumentToTemplateKeyString(component_args->value.p[j], result);
    }
    StringAppendChar(result, '>');
  }
}

static bool AppendNamedLexicalStructPath(Struct* str, String* result) {
  if (str == NULL || str->tag_name == NULL ||
      str->tag_name->value[0] == '<' ||
      (str->tag_symbol != NULL && str->tag_symbol->flags.invented)) {
    return false;
  }
  if (str->lexical_parent != NULL &&
      !AppendNamedLexicalStructPath(str->lexical_parent, result)) {
    return false;
  }
  StringAppendString(result, str->tag_name);
  StringAppend(result, "::");
  return true;
}

void TypeRecordToTemplateKeyString(TypeRecord* type, String* result) {
  if (type == NULL) {
    StringAppend(result, "<invalid-type>");
    return;
  }
  switch (type->declarator) {
    case kDeclPrimitive:
      if (TypeIsUnknown(type) && type->template_origin != NULL &&
          type->template_arguments != NULL) {
        QualifiersToString(GetQualifiers(type), result);
        if (GetQualifiers(type) != 0) {
          StringAppend(result, " ");
        }
        StringAppend(result, "$A");
        StringAppendString(result, &type->template_origin->name);
        StringPrintf(result, "@%" PRIu64 "<",
                     (uint64_t)type->template_origin->location);
        for (size_t i = 0; i < type->template_arguments->length; i++) {
          if (i != 0) {
            StringAppendChar(result, ',');
          }
          TemplateArgumentToTemplateKeyString(
              type->template_arguments->value.p[i], result);
        }
        StringAppendChar(result, '>');
        if (TypeDependentOf(type)->dependent_member_name != NULL) {
          StringAppend(result, "::");
          StringAppendString(result,
                             TypeDependentOf(type)->dependent_member_name);
          AppendDependentMemberTemplateArgsToKey(type, result);
        }
        break;
      }
      if (TypeIsUnknown(type) && type->template_parameter_index >= 0) {
        QualifiersToString(GetQualifiers(type), result);
        if (GetQualifiers(type) != 0) {
          StringAppend(result, " ");
        }
        StringPrintf(result, "$T%d", type->template_parameter_index);
        if (TypeDependentOf(type)->dependent_member_name != NULL) {
          StringAppend(result, "::");
          StringAppendString(result,
                             TypeDependentOf(type)->dependent_member_name);
          AppendDependentMemberTemplateArgsToKey(type, result);
        }
        break;
      }
      QualifiersToString(GetQualifiers(type), result);
      if (GetQualifiers(type) != 0) {
        StringAppend(result, " ");
      }
      TypeToString(CanonicalPrimitiveType(type->type), result);
      if (TypeIsStructOrUnion(type)) {
        Struct* str = type->info.struct_info;
        if (str != NULL && str->tag_name != NULL) {
          StringAppend(result, " ");
          if (str->tag_symbol != NULL && str->tag_symbol->namespace_ != NULL &&
              str->tag_symbol->namespace_ != compiler->global_namespace) {
            StringAppendString(result,
                               &str->tag_symbol->namespace_->qualified_name);
            StringAppend(result, "::");
          }
          bool has_stable_lexical_path =
              AppendNamedLexicalStructPath(str->lexical_parent, result);
          if (TypeIsDeferredClassSpecialization(type)) {
            // Its struct is the primary's.  Spell the name the instantiated
            // class will have, or `Box<unique_ptr<A>>` and
            // `Box<unique_ptr<B>>` would share one instantiation.
            String specialization_name;
            StringInit(&specialization_name, NULL);
            AppendTemplateInstantiationName(&specialization_name,
                                            type->template_origin,
                                            type->template_arguments);
            StringAppendString(result, &specialization_name);
            StringDestruct(&specialization_name);
          } else if (str->tag_name->value[0] != '<') {
            StringAppendString(result, str->tag_name);
          }
          // The per-struct suffix disambiguates types whose tag *name* is not
          // by itself a unique identifier: lambda closure types, unnamed
          // structs, and local plain classes.  Named namespace-scope classes
          // (`std::ostreambuf_iterator`) and named nested classes
          // (`set<K>::iterator`) are already unique; a `$S<serial>` here
          // leaked the process-wide creation counter into mangled template
          // names, so the same instantiation got a different symbol in libc
          // than in a user program.
          //
          // A class template specialization carries its arguments in the tag
          // name (e.g. `char_traits<char>`).  TypeEqual ignores `$S...` for
          // those (see CXXStructTagNameEqual); emitting the suffix would split
          // one logical type into two instantiations.
          bool is_invented =
              str->tag_symbol != NULL && str->tag_symbol->flags.invented;
          bool is_anonymous = str->tag_name->value[0] == '<';
          // A function template's local class with member functions is rebuilt
          // under its own tag symbol, which is not block-scope.
          bool is_local_class =
              (str->tag_symbol != NULL &&
               str->tag_symbol->flags.is_block_scope) ||
              (str->lexical_parent == NULL &&
               str->access_enclosing_function != NULL);
          bool is_template_specialization =
              (str->tag_symbol != NULL && str->tag_symbol->type != NULL &&
               (str->tag_symbol->type->template_origin != NULL ||
                str->tag_symbol->type->template_arguments != NULL)) ||
              strchr(str->tag_name->value, '<') != NULL;
          if (is_invented || is_anonymous ||
              (is_local_class && !is_template_specialization &&
               !has_stable_lexical_path)) {
            StringPrintf(result, "$S%d", str->serial);
          }
        }
      } else if (TypeIsEnum(type)) {
        // The tag name alone is not an identity.  `atomic<PerThreadSynch::State>`
        // and `atomic<MapFieldBase::State>` must not share an instantiation.
        Enum* e = type->info.enum_info;
        if (e != NULL && e->tag_name != NULL) {
          if (e->tag_symbol != NULL && e->tag_symbol->namespace_ != NULL &&
              e->tag_symbol->namespace_ != compiler->global_namespace) {
            StringAppendString(result,
                               &e->tag_symbol->namespace_->qualified_name);
            StringAppend(result, "::");
          }
          StringAppendString(result, e->tag_name);
          StringAppendChar(result, '{');
          for (size_t i = 0; i < e->constants.length; i++) {
            Symbol* constant = e->constants.value.p[i];
            if (i != 0) {
              StringAppendChar(result, ',');
            }
            if (constant != NULL && constant->name.value != NULL) {
              StringAppendString(result, &constant->name);
            }
          }
          StringAppendChar(result, '}');
        }
      }
      break;

    case kDeclPointer:
      TypeRecordToTemplateKeyString(type->next, result);
      StringAppendChar(result, '*');
      if (GetQualifiers(type) != 0) {
        StringAppend(result, " ");
      }
      QualifiersToString(GetQualifiers(type), result);
      break;

    case kDeclMemberPointer: {
      StringAppend(result, "$M");
      Struct* str = type->info.struct_info;
      if (type->template_parameter_index >= 0) {
        StringPrintf(result, "$T%d", type->template_parameter_index);
      } else if (str != NULL) {
        if (str->tag_symbol != NULL && str->tag_symbol->namespace_ != NULL &&
            str->tag_symbol->namespace_ != compiler->global_namespace) {
          StringAppendString(result,
                             &str->tag_symbol->namespace_->qualified_name);
          StringAppend(result, "::");
        }
        if (str->tag_name != NULL) {
          StringAppendString(result, str->tag_name);
        }
        StringPrintf(result, "$S%d", str->serial);
      } else {
        StringAppend(result, "<class>");
      }
      StringAppendChar(result, '{');
      TypeRecordToTemplateKeyString(type->next, result);
      StringAppendChar(result, '}');
      QualifiersToString(GetQualifiers(type), result);
      break;
    }

    case kDeclReference:
    case kDeclRValueReference:
      TypeRecordToTemplateKeyString(type->next, result);
      StringAppend(result,
                   type->declarator == kDeclRValueReference ? "&&" : "&");
      break;

    case kDeclArray:
      TypeRecordToTemplateKeyString(type->next, result);
      if (type->info.array.is_dependent_bound) {
        StringAppend(result, "[$dependent]");
      } else if (type->info.array.is_vla) {
        StringAppend(result, "[*]");
      } else {
        StringPrintf(result, "[%d]", type->info.array.size.fixed);
      }
      if (GetQualifiers(type) != 0) {
        StringAppendChar(result, '$');
        QualifiersToString(GetQualifiers(type), result);
      }
      break;

    case kDeclVector:
      TypeRecordToTemplateKeyString(type->next, result);
      StringPrintf(result, "$vector%d", type->info.array.size.fixed);
      break;

    case kDeclFunction:
      // The return and parameter types need key spellings of their own:
      // `function<Box<A>()>` and `function<Box<B>()>` are different types even
      // when their display names agree.
      TypeRecordToTemplateKeyString(type->next, result);
      StringAppendChar(result, '(');
      for (size_t i = 0; i < type->info.function.prototype.length; i++) {
        Symbol* formal = type->info.function.prototype.value.p[i];
        if (i != 0) {
          StringAppendChar(result, ',');
        }
        TypeRecordToTemplateKeyString(formal->type, result);
      }
      StringAppend(result, type->info.function.varargs ? "...)" : ")");
      if (type->info.function.is_const_member) {
        StringAppend(result, "$const");
      }
      if (type->info.function.is_volatile_member) {
        StringAppend(result, "$volatile");
      }
      if (type->info.function.ref_qualifier == kCXXRefQualifierLValue) {
        StringAppend(result, "$ref");
      } else if (type->info.function.ref_qualifier ==
                 kCXXRefQualifierRValue) {
        StringAppend(result, "$rref");
      }
      if (type->info.function.is_noexcept) {
        StringAppend(result, "$noexcept");
      }
      break;
  }
}

//
// The type parser: a recursive descent parser for the C language's complex
// type system.
//
