//
//  symbol.c
//  c_compiler
//
//  Created by David Allison on 10/28/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "symbol.h"
#include "concepts.h"
#include "type_internal.h"

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"
#include "compiler.h"
#include "constexpr.h"
#include "dstring.h"
#include "member_pointer.h"
#include "module_identity.h"
#include "symbol_table.h"
#include "type_template_internal.h"

bool StorageIs(Storage storage, Storage value) {
  return (storage & value) != 0;
}

// Normalizes an attribute name by stripping a surrounding "__" pair, so that
// "__packed__" is treated the same as "packed" (as GCC does).
static void NormalizeAttributeName(String* name) {
  size_t len = name->length;
  if (len >= 5 && name->value[0] == '_' && name->value[1] == '_' &&
      name->value[len - 1] == '_' && name->value[len - 2] == '_') {
    String stripped = {0};
    StringInitFromSegment(&stripped, name->value + 2, len - 4);
    StringSetString(name, &stripped);
    StringDestruct(&stripped);
  }
}

Attribute* NewAttribute(const char* name) {
  Attribute* attr = malloc(sizeof(Attribute));
  StringInit(&attr->name, name);
  NormalizeAttributeName(&attr->name);
  StringInit(&attr->attribute_namespace, NULL);
  StringInit(&attr->token, attr->name.value);
  VectorInit(&attr->args);
  attr->dependent_alignas_type = NULL;
  attr->dependent_alignas_expr = NULL;
  attr->annotation_expr = NULL;
  attr->annotation_value = NULL;
  attr->location = SOURCE_LOCATION_MISSING;
  attr->dependent_alignas_is_pack_expansion = false;
  return attr;
}

void AttributeSetCXXIdentity(Attribute* attr, const char* namespace_name,
                             const char* token) {
  if (attr == NULL) {
    return;
  }
  StringSet(&attr->attribute_namespace, namespace_name);
  StringSet(&attr->token, token);
}

void AttributeDestruct(Attribute* attr) {
  StringDestruct(&attr->name);
  StringDestruct(&attr->attribute_namespace);
  StringDestruct(&attr->token);
  VectorDestructWithContents(&attr->args, (VectorElementDestructor)StringDestruct,
                             /*free_element=*/true);
  TypeRecordDelete(attr->dependent_alignas_type);
  ASTNodeDelete(attr->dependent_alignas_expr);
  ASTNodeDelete(attr->annotation_expr);
}

void AttributeDelete(Attribute* attr) {
  if (attr == NULL) {
    return;
  }
  AttributeDestruct(attr);
  free(attr);
}

void AttributeAddArg(Attribute* attr, const char* arg, size_t length) {
  VectorAppend(&attr->args, NewStringWithLength(arg, length));
}

Attribute* AttributeClone(Attribute* attr) {
  Attribute* copy = malloc(sizeof(Attribute));
  StringInit(&copy->name, attr->name.value);
  StringInit(&copy->attribute_namespace, attr->attribute_namespace.value);
  StringInit(&copy->token, attr->token.value);
  VectorInit(&copy->args);
  for (size_t i = 0; i < attr->args.length; i++) {
    String* a = attr->args.value.p[i];
    VectorAppend(&copy->args, NewString(a->value));
  }
  copy->dependent_alignas_type =
      attr->dependent_alignas_type != NULL
          ? TypeRecordCopy(attr->dependent_alignas_type)
          : NULL;
  copy->dependent_alignas_expr =
      ASTNodeClone(attr->dependent_alignas_expr, IdentityCloneNode,
                   NULL, NULL);
  copy->annotation_expr =
      ASTNodeClone(attr->annotation_expr, IdentityCloneNode, NULL, NULL);
  copy->annotation_value = attr->annotation_value;
  copy->location = attr->location;
  copy->dependent_alignas_is_pack_expansion =
      attr->dependent_alignas_is_pack_expansion;
  return copy;
}

const char* AttributeIdentifier(const Attribute* attr) {
  if (attr == NULL) {
    return NULL;
  }
  return attr->token.value != NULL ? attr->token.value : attr->name.value;
}

bool AttributeIdentityEqual(const Attribute* left, const Attribute* right,
                            bool ignore_namespace, bool ignore_arguments) {
  if (left == right) {
    return true;
  }
  if (left == NULL || right == NULL) {
    return false;
  }
  if (!ignore_namespace &&
      !StringEqualString((String*)&left->attribute_namespace,
                         (String*)&right->attribute_namespace)) {
    return false;
  }
  const char* left_token = AttributeIdentifier(left);
  const char* right_token = AttributeIdentifier(right);
  if (left_token == NULL || right_token == NULL ||
      strcmp(left_token, right_token) != 0) {
    return false;
  }
  if (ignore_arguments) {
    return true;
  }
  if (left->args.length != right->args.length) {
    return false;
  }
  for (size_t i = 0; i < left->args.length; i++) {
    if (!StringEqualString(left->args.value.p[i], right->args.value.p[i])) {
      return false;
    }
  }
  return true;
}

size_t AttributeArgCount(Attribute* attr) { return attr->args.length; }

const char* AttributeArgString(Attribute* attr, size_t index) {
  if (index >= attr->args.length) {
    return NULL;
  }
  return ((String*)attr->args.value.p[index])->value;
}

bool AttributeArgInt(Attribute* attr, size_t index, long* value) {
  const char* s = AttributeArgString(attr, index);
  if (s == NULL || *s == '\0') {
    return false;
  }
  // init_priority((101)) and similar GCC spellings wrap the constant in
  // parentheses.  Skip a balanced outer pair around the integer.
  while (isspace((unsigned char)*s)) {
    s++;
  }
  int depth = 0;
  while (*s == '(') {
    s++;
    depth++;
    while (isspace((unsigned char)*s)) {
      s++;
    }
  }
  char* end = NULL;
  long v = strtol(s, &end, 10);
  if (end == s) {
    return false;
  }
  while (isspace((unsigned char)*end)) {
    end++;
  }
  while (depth > 0) {
    if (*end != ')') {
      return false;
    }
    end++;
    depth--;
    while (isspace((unsigned char)*end)) {
      end++;
    }
  }
  if (*end != '\0') {
    return false;
  }
  *value = v;
  return true;
}

int AttributeListAlignment(const Vector* attrs, int bare_alignment) {
  int alignment = 0;
  for (size_t i = 0; attrs != NULL && i < attrs->length; i++) {
    Attribute* attr = attrs->value.p[i];
    if (attr == NULL || !StringEqual(&attr->name, "aligned") ||
        attr->dependent_alignas_type != NULL ||
        attr->dependent_alignas_expr != NULL) {
      continue;
    }
    long n = 0;
    int a = 0;
    if (AttributeArgCount(attr) == 0) {
      a = bare_alignment;
    } else if (AttributeArgInt(attr, 0, &n) && n > 0 && n <= 0x7fffffff) {
      a = (int)n;
    }
    if (a > alignment) {
      alignment = a;
    }
  }
  return alignment;
}

Attribute* AttributeListFind(const Vector* attrs, const char* name) {
  for (size_t i = 0; i < attrs->length; i++) {
    Attribute* attr = attrs->value.p[i];
    if (StringEqual(&attr->name, name)) {
      return attr;
    }
  }
  return NULL;
}

bool AttributeListHas(const Vector* attrs, const char* name) {
  return AttributeListFind(attrs, name) != NULL;
}

void AttributeListDestruct(Vector* attrs) {
  VectorDestructWithContents(attrs, (VectorElementDestructor)AttributeDestruct,
                             /*free_element=*/true);
}

void AttributeListClone(Vector* dest, const Vector* src) {
  VectorInit(dest);
  for (size_t i = 0; i < src->length; i++) {
    VectorAppend(dest, AttributeClone((Attribute*)src->value.p[i]));
  }
}

// Replaces the asm name with a copy of `name`; NULL or "" leaves none.  `name`
// may be the current asm name.
static void StoreAsmName(Symbol* symbol, const char* name) {
  char* copy = NULL;
  if (name != NULL && name[0] != '\0') {
    size_t size = strlen(name) + 1;
    copy = malloc(size);
    memcpy(copy, name, size);
  }
  free(symbol->asm_name_);
  symbol->asm_name_ = copy;
}

void SymbolInit(Symbol* sym, const char* name, struct TypeRecord* type,
                Storage storage) {
  StringInit(&sym->name, name);
  sym->asm_name_ = NULL;
  sym->asm_name_deferred = false;
  sym->namespace_ = NULL;
  sym->type = NULL;
  sym->storage = storage;
  sym->flags.is_defined = false;
  sym->flags.is_tentative_decl = false;
  sym->flags.is_forward_declared = false;
  sym->flags.is_local = false;
  sym->flags.is_block_scope = false;
  sym->flags.is_argument = false;
  sym->flags.is_temp = false;
  sym->flags.address_taken = false;
  sym->flags.used = false;
  sym->flags.invented = false;
  sym->flags.is_inline_defn = false;
  sym->flags.value_set = false;
  sym->flags.noreturn = false;
  sym->flags.always_inline = false;
  sym->flags.noinline = false;
  sym->flags.is_using_alias = false;
  sym->flags.is_overloaded = false;
  sym->flags.is_template = false;
  sym->flags.is_template_parameter = false;
  sym->flags.is_template_type_parameter = false;
  sym->flags.is_template_template_parameter = false;
  sym->flags.is_parameter_pack = false;
  sym->flags.is_constexpr = false;
  sym->flags.is_constinit = false;
  sym->flags.is_weak = false;
  sym->flags.is_c_linkage = false;
  sym->flags.is_exported = false;
  sym->flags.is_concept = false;
  sym->flags.is_module_private = false;
  sym->flags.is_explicit_specialization = false;
  sym->flags.is_name_independent = false;
  sym->flags.name_independent_lookup_ambiguous = false;
  sym->flags.is_using_directive = false;
  sym->value.fvalue = 0;
  sym->stack_offset = 0;
  sym->lexical_scope = 0;
  sym->lambda_capture_by_reference = false;
  sym->overload_next = NULL;
  sym->is_constexpr_representable = false;
  sym->requires_ast_constexpr = false;
  sym->cxx_linkage = kCXXLinkageExternal;
  sym->module_identity = NULL;
  sym->location = 0;
  sym->usage_info.reads = 0;
  sym->usage_info.used_in_loop = 0;
  sym->id = compiler->next_symbol_id++;
  sym->attributes_ = NULL;
  sym->template_parameter_index = -1;
  SymbolSetType(sym, type);
  sym->codegen = NULL;
  sym->is_imported_module_symbol = false;
  sym->destruction_complete = false;
  sym->is_read = false;
  sym->is_structured_binding_object = false;
  sym->is_nrvo = false;
  sym->instantiation_depth = 0;
  sym->member_lookup_class = NULL;
  sym->extra = NULL;
}

const Vector kNoSymbolAttributes = {{0}};

const SymbolExtra kEmptySymbolExtra = {
    .dependent_value_template_parameter_index = -1,
    .structured_binding_pack_size = -2,
};

SymbolExtra* SymbolMutableExtra(Symbol* symbol) {
  if (symbol->extra == NULL) {
    symbol->extra = malloc(sizeof(SymbolExtra));
    *symbol->extra = kEmptySymbolExtra;
  }
  return symbol->extra;
}

void SymbolSetDependentValueTemplateParameterIndex(Symbol* symbol, int index) {
  if (index != kEmptySymbolExtra.dependent_value_template_parameter_index ||
      symbol->extra != NULL) {
    SymbolMutableExtra(symbol)->dependent_value_template_parameter_index =
        index;
  }
}

void SymbolSetStructuredBindingPackSize(Symbol* symbol, int size) {
  if (size != kEmptySymbolExtra.structured_binding_pack_size ||
      symbol->extra != NULL) {
    SymbolMutableExtra(symbol)->structured_binding_pack_size = size;
  }
}

void SymbolCloneDefaultArgument(Symbol* to, const Symbol* from) {
  ASTNode* argument = SymbolExtraOf(from)->default_argument;
  if (argument == NULL && to->extra == NULL) {
    return;
  }
  SymbolMutableExtra(to)->default_argument =
      ASTNodeClone(argument, IdentityCloneNode, NULL, NULL);
}

Symbol* NewSymbol(const char* name, struct TypeRecord* type, Storage storage) {
  Symbol* sym = malloc(sizeof(Symbol));
  SymbolInit(sym, name, type, storage);
  return sym;
}

void SymbolBackupImportedFunctionTemplateParameters(Symbol* symbol) {
  if (symbol == NULL || !symbol->is_imported_module_symbol ||
      symbol->type == NULL || !TypeIsFunction(symbol->type) ||
      !symbol->flags.is_template) {
    return;
  }
  Vector* backup =
      &SymbolMutableExtra(symbol)->imported_function_template_parameters_backup;
  VectorDestructWithContents(backup,
                             (VectorElementDestructor)TemplateParameterDelete,
                             /*free_element=*/false);
  VectorInit(backup);
  const Vector* live =
      &FunctionExtraOf(&symbol->type->info.function)->template_parameters;
  for (size_t i = 0; i < live->length; i++) {
    TemplateParameter* param = live->value.p[i];
    if (param != NULL) {
      VectorAppend(backup, TemplateParameterCopy(param));
    }
  }
}

void SymbolRestoreImportedFunctionTemplateParameters(Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type) ||
      FunctionExtraOf(&symbol->type->info.function)
              ->template_parameters.length > 0 ||
      SymbolExtraOf(symbol)
              ->imported_function_template_parameters_backup.length == 0) {
    return;
  }
  const Vector* backup =
      &symbol->extra->imported_function_template_parameters_backup;
  for (size_t i = 0; i < backup->length; i++) {
    TemplateParameter* param = backup->value.p[i];
    if (param != NULL) {
      VectorAppend(&FunctionMutableExtra(&symbol->type->info.function)
                        ->template_parameters,
                   TemplateParameterCopy(param));
    }
  }
  if (FunctionExtraOf(&symbol->type->info.function)
          ->template_parameters.length > 0) {
    FunctionMutableExtra(&symbol->type->info.function)
        ->template_parameter_count =
        (int)FunctionExtraOf(&symbol->type->info.function)
            ->template_parameters.length;
  }
}

static void SymbolClearAttributes(Symbol* symbol) {
  if (symbol->attributes_ != NULL) {
    AttributeListDestruct(symbol->attributes_);
    free(symbol->attributes_);
    symbol->attributes_ = NULL;
  }
}

void SymbolDestruct(Symbol* symbol) {
  if (symbol == NULL || symbol->destruction_complete) {
    return;
  }
  // Set this before following owned links so cycles and shared imported graph
  // references make destruction idempotent.
  symbol->destruction_complete = true;
  StringDestruct(&symbol->name);
  free(symbol->asm_name_);
  symbol->asm_name_ = NULL;
  TypeRecordDelete(symbol->type);
  symbol->module_identity = NULL;
  SymbolClearAttributes(symbol);
  if (symbol->codegen != NULL) {
    free(symbol->codegen->target_symbol_name);
    free(symbol->codegen);
    symbol->codegen = NULL;
  }
  SymbolExtra* extra = symbol->extra;
  if (extra != NULL) {
    symbol->extra = NULL;
    ASTNodeDelete(extra->default_argument);
    ASTNodeDelete(extra->constexpr_initializer);
    VariableTemplate* variable_template = extra->variable_template;
    if (variable_template != NULL) {
      ASTNodeDelete(variable_template->initializer);
      VectorDestructWithContents(
          &variable_template->parameters,
          (VectorElementDestructor)TemplateParameterDelete,
          /*free_element=*/false);
      ConstraintExprDelete(variable_template->associated_constraint);
      VectorDestructWithContents(
          &variable_template->partial_specializations,
          (VectorElementDestructor)ClassTemplatePartialSpecializationDelete,
          /*free_element=*/false);
      free(variable_template);
    }
    if (extra->alias_template != NULL) {
      VectorDestructWithContents(
          &extra->alias_template->parameters,
          (VectorElementDestructor)TemplateParameterDelete,
          /*free_element=*/false);
      free(extra->alias_template);
    }
    ConstraintExprDelete(extra->associated_constraint);
    if (extra->template_template_parameters != NULL) {
      VectorDeleteWithContents(
          extra->template_template_parameters,
          (VectorElementDestructor)TemplateParameterDelete,
          /*free_element=*/false);
    }
    ConceptDelete(extra->concept_definition);
    VectorDestructWithContents(
        &extra->imported_function_template_parameters_backup,
        (VectorElementDestructor)TemplateParameterDelete,
        /*free_element=*/false);
    if (extra->local_class_names != NULL) {
      VectorDeleteWithContents(extra->local_class_names,
                               (VectorElementDestructor)StringDelete,
                               /*free_element=*/false);
    }
    if (extra->static_data_member_template_arguments != NULL) {
      VectorDeleteWithContents(extra->static_data_member_template_arguments,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
    }
    free(extra);
  }
  if (symbol->overload_next != NULL) {
    SymbolDelete(symbol->overload_next);
  }
}

void SymbolDelete(Symbol* symbol) {
  if (symbol == NULL) {
    return;
  }
  bool graph_owned = symbol->is_imported_module_symbol;
  SymbolDestruct(symbol);
  if (!graph_owned) {
    free(symbol);
  }
}

void SymbolAddAttribute(Symbol* symbol, Attribute* attribute) {
  if (symbol->attributes_ == NULL) {
    symbol->attributes_ = NewVector();
  }
  VectorAppend(symbol->attributes_, attribute);  // Takes ownership.
}

void SymbolSetAlignment(Symbol* symbol, int alignment) {
  if (alignment != 0 || symbol->extra != NULL) {
    SymbolMutableExtra(symbol)->alignment = alignment;
  }
}

static SymbolCodegen* SymbolMutableCodegen(Symbol* symbol) {
  if (symbol->codegen == NULL) {
    symbol->codegen = calloc(1, sizeof(SymbolCodegen));
  }
  return symbol->codegen;
}

void SymbolSetDIE(Symbol* symbol, struct DIE* die) {
  if (die != NULL || symbol->codegen != NULL) {
    SymbolMutableCodegen(symbol)->die = die;
  }
}

void SymbolSetCachedTargetName(Symbol* symbol, char* name) {
  if (name == NULL && symbol->codegen == NULL) {
    return;
  }
  SymbolCodegen* codegen = SymbolMutableCodegen(symbol);
  free(codegen->target_symbol_name);
  codegen->target_symbol_name = name;
}

void SymbolAppendAttributes(Symbol* symbol, const Vector* attributes) {
  for (size_t i = 0; attributes != NULL && i < attributes->length; i++) {
    SymbolAddAttribute(symbol, attributes->value.p[i]);
  }
}

void SymbolSetAttributeCopies(Symbol* symbol, const Vector* attributes) {
  if (attributes != NULL && attributes == symbol->attributes_) {
    return;
  }
  SymbolClearAttributes(symbol);
  for (size_t i = 0; attributes != NULL && i < attributes->length; i++) {
    SymbolAddAttribute(symbol, AttributeClone(attributes->value.p[i]));
  }
}

void SymbolMergeAttributeCopies(Symbol* symbol, const Vector* attributes) {
  for (size_t i = 0; attributes != NULL && i < attributes->length; i++) {
    Attribute* attr = attributes->value.p[i];
    if (attr == NULL || attr->name.value == NULL) {
      continue;
    }
    if (SymbolHasAttribute(symbol, attr->name.value)) {
      continue;
    }
    SymbolAddAttribute(symbol, AttributeClone(attr));
  }
}

static bool CXXSymbolShouldMangle(Symbol* symbol) {
  if (!CompilerIsCXX() || symbol == NULL || symbol->type == NULL ||
      !TypeIsFunction(symbol->type)) {
    return false;
  }
  if (symbol->flags.is_c_linkage) {
    return false;
  }
  if (symbol->asm_name_ != NULL) {
    return false;
  }
  if (strcmp(symbol->name.value, "main") == 0 &&
      symbol->type->info.function.cxx_member_owner == NULL &&
      symbol->namespace_ == NULL) {
    return false;
  }
  return true;
}

typedef struct {
  const char* name;
  const char* encoding;
} CXXOperatorEncodingEntry;

static int CompareCXXOperatorEncodingEntry(const void* key,
                                           const void* element) {
  const char* name = key;
  const CXXOperatorEncodingEntry* entry = element;
  return strcmp(name, entry->name);
}

static const char* CXXOperatorEncoding(const char* name) {
  static const CXXOperatorEncodingEntry entries[] = {
      {"operator co_await", "aw"},
      {"operator delete", "dl"},
      {"operator delete[]", "da"},
      {"operator new", "nw"},
      {"operator new[]", "na"},
      {"operator!", "nt"},
      {"operator!=", "ne"},
      {"operator%", "rm"},
      {"operator%=", "rM"},
      {"operator&", "an"},
      {"operator&&", "aa"},
      {"operator&=", "aN"},
      {"operator()", "cl"},
      {"operator*", "ml"},
      {"operator*=", "mL"},
      {"operator+", "pl"},
      {"operator++", "pp"},
      {"operator+=", "pL"},
      {"operator,", "cm"},
      {"operator-", "mi"},
      {"operator--", "mm"},
      {"operator-=", "mI"},
      {"operator->", "pt"},
      {"operator->*", "pm"},
      {"operator/", "dv"},
      {"operator/=", "dV"},
      {"operator<", "lt"},
      {"operator<<", "ls"},
      {"operator<<=", "lS"},
      {"operator<=", "le"},
      {"operator<=>", "ss"},
      {"operator=", "aS"},
      {"operator==", "eq"},
      {"operator>", "gt"},
      {"operator>=", "ge"},
      {"operator>>", "rs"},
      {"operator>>=", "rS"},
      {"operator[]", "ix"},
      {"operator^", "eo"},
      {"operator^=", "eO"},
      {"operator|", "or"},
      {"operator|=", "oR"},
      {"operator||", "oo"},
      {"operator~", "co"},
  };
  const CXXOperatorEncodingEntry* entry =
      bsearch(name, entries, sizeof(entries) / sizeof(entries[0]),
              sizeof(entries[0]), CompareCXXOperatorEncodingEntry);
  return entry != NULL ? entry->encoding : NULL;
}

// The mangler writes a marked encoding: kCXXMarkOpen 'C' ... kCXXMarkClose
// brackets an Itanium substitution candidate, kCXXMarkOpen 'N' ...
// kCXXMarkClose a nested name, kCXXStdMark the global std namespace, and
// kCXXSlotMark a substitution table entry that nothing can refer to.
// CompressCXXMangledName turns it into the final name.
#define kCXXMarkOpen '\x01'
#define kCXXMarkClose '\x02'
static const char kCXXStdMark[] = {kCXXMarkOpen, 'S', kCXXMarkClose, '\0'};
static const char kCXXNestedMark[] = {kCXXMarkOpen, 'N', '\0'};
static const char kCXXSlotMark[] = {kCXXMarkOpen, 'U', kCXXMarkClose, '\0'};

// Brackets out[start..] as a substitution candidate.
static void CXXMarkCandidate(String* out, size_t start) {
  static const char open[] = {kCXXMarkOpen, 'C'};
  size_t length = out->length;
  StringAppendSegment(out, open, sizeof(open));
  memmove(out->value + start + sizeof(open), out->value + start,
          length - start);
  memcpy(out->value + start, open, sizeof(open));
  StringAppendChar(out, kCXXMarkClose);
}

static void CXXOpenNestedName(String* out) {
  StringAppend(out, kCXXNestedMark);
}

static void CXXCloseNestedName(String* out) {
  StringAppendChar(out, kCXXMarkClose);
}

typedef struct {
  size_t start;
  size_t length;
  uint64_t hash;
} CXXSubstitutionCandidate;

typedef struct {
  const char* raw;
  size_t* close;  // Index of the kCXXMarkClose matching each kCXXMarkOpen.
  String* out;
  CXXSubstitutionCandidate* candidates;
  size_t candidate_count;
  size_t candidate_capacity;
} CXXNameCompressor;

static uint64_t HashCXXCandidate(const char* raw, size_t length) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (size_t i = 0; i < length; i++) {
    hash ^= (unsigned char)raw[i];
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

static void AppendCXXSubstitution(String* out, size_t index) {
  StringAppendChar(out, 'S');
  if (index > 0) {
    char digits[16];
    size_t start = sizeof(digits);
    size_t value = index - 1;
    do {
      size_t digit = value % 36;
      digits[--start] = (char)(digit < 10 ? '0' + digit : 'A' + (digit - 10));
      value /= 36;
    } while (value != 0);
    StringAppendSegment(out, digits + start, sizeof(digits) - start);
  }
  StringAppendChar(out, '_');
}

// The standard abbreviations for candidates that are not themselves
// substitution candidates.
static const char* CXXStandardAbbreviation(const char* raw, size_t length) {
#define CXX_STD_TEMPLATE(name) \
  "\x01"                       \
  "C"                          \
  "\x01"                       \
  "C"                          \
  "\x01"                       \
  "S"                          \
  "\x02" name "\x02"
#define CXX_STD_CHAR_TRAITS         \
  CXX_STD_TEMPLATE("11char_traits") \
  "IcE"                             \
  "\x02"
#define CXX_STD_CHAR_ALLOCATOR   \
  CXX_STD_TEMPLATE("9allocator") \
  "IcE"                          \
  "\x02"
  static const struct {
    const char* raw;
    const char* abbreviation;
  } abbreviations[] = {
      {"\x01"
       "C"
       "\x01"
       "S"
       "\x02"
       "9allocator"
       "\x02",
       "Sa"},
      {"\x01"
       "C"
       "\x01"
       "S"
       "\x02"
       "12basic_string"
       "\x02",
       "Sb"},
      {CXX_STD_TEMPLATE(
           "12basic_string") "Ic" CXX_STD_CHAR_TRAITS CXX_STD_CHAR_ALLOCATOR "E"
                             "\x02",
       "Ss"},
      {CXX_STD_TEMPLATE("13basic_istream") "Ic" CXX_STD_CHAR_TRAITS "E"
                                           "\x02",
       "Si"},
      {CXX_STD_TEMPLATE("13basic_ostream") "Ic" CXX_STD_CHAR_TRAITS "E"
                                           "\x02",
       "So"},
      {CXX_STD_TEMPLATE("14basic_iostream") "Ic" CXX_STD_CHAR_TRAITS "E"
                                            "\x02",
       "Sd"},
  };
#undef CXX_STD_CHAR_ALLOCATOR
#undef CXX_STD_CHAR_TRAITS
#undef CXX_STD_TEMPLATE
  for (size_t i = 0; i < sizeof(abbreviations) / sizeof(abbreviations[0]);
       i++) {
    if (strlen(abbreviations[i].raw) == length &&
        memcmp(abbreviations[i].raw, raw, length) == 0) {
      return abbreviations[i].abbreviation;
    }
  }
  return NULL;
}

static void CompressCXXRange(CXXNameCompressor* c, size_t begin, size_t end);

// An entry of length 0 matches no candidate.
static void AddCXXCandidate(CXXNameCompressor* c, size_t start, size_t length,
                            uint64_t hash) {
  if (c->candidate_count == c->candidate_capacity) {
    c->candidate_capacity =
        c->candidate_capacity != 0 ? c->candidate_capacity * 2 : 16;
    c->candidates =
        realloc(c->candidates, c->candidate_capacity * sizeof(*c->candidates));
  }
  c->candidates[c->candidate_count++] =
      (CXXSubstitutionCandidate){start, length, hash};
}

// Writes the candidate opened at `open`, or its substitution if the same
// candidate came earlier.  Returns true for a substitution.
static bool CompressCXXCandidate(CXXNameCompressor* c, size_t open) {
  size_t close = c->close[open];
  const char* key = c->raw + open;
  size_t length = close + 1 - open;
  uint64_t hash = HashCXXCandidate(key, length);
  for (size_t i = 0; i < c->candidate_count; i++) {
    CXXSubstitutionCandidate* candidate = &c->candidates[i];
    if (candidate->hash == hash && candidate->length == length &&
        memcmp(c->raw + candidate->start, key, length) == 0) {
      AppendCXXSubstitution(c->out, i);
      return true;
    }
  }
  const char* abbreviation = CXXStandardAbbreviation(key, length);
  if (abbreviation != NULL) {
    StringAppend(c->out, abbreviation);
    return false;
  }
  CompressCXXRange(c, open + 2, close);
  AddCXXCandidate(c, open, length, hash);
  return false;
}

// A nested name that is wholly one substitution is written without its N...E.
static void CompressCXXNestedName(CXXNameCompressor* c, size_t open) {
  size_t close = c->close[open];
  size_t inner = open + 2;
  size_t mark = c->out->length;
  StringAppendChar(c->out, 'N');
  if (c->raw[inner] == kCXXMarkOpen && c->raw[inner + 1] == 'C' &&
      c->close[inner] + 1 == close) {
    if (CompressCXXCandidate(c, inner)) {
      String* out = c->out;
      memmove(out->value + mark, out->value + mark + 1, out->length - mark - 1);
      out->length--;
      out->value[out->length] = '\0';
      return;
    }
  } else {
    CompressCXXRange(c, inner, close);
  }
  StringAppendChar(c->out, 'E');
}

static void CompressCXXRange(CXXNameCompressor* c, size_t begin, size_t end) {
  size_t i = begin;
  while (i < end) {
    if (c->raw[i] != kCXXMarkOpen) {
      size_t run = i;
      while (run < end && c->raw[run] != kCXXMarkOpen) {
        run++;
      }
      StringAppendSegment(c->out, c->raw + i, run - i);
      i = run;
      continue;
    }
    switch (c->raw[i + 1]) {
      case 'C':
        CompressCXXCandidate(c, i);
        break;
      case 'N':
        CompressCXXNestedName(c, i);
        break;
      case 'S':
        StringAppend(c->out, "St");
        break;
      case 'U':
        AddCXXCandidate(c, i, 0, 0);
        break;
      default:
        assert(false);
        break;
    }
    i = c->close[i] + 1;
  }
}

// Replaces the marked encoding in name[start..] by its final form.
static void CompressCXXMangledName(String* name, size_t start) {
  if (memchr(name->value + start, kCXXMarkOpen, name->length - start) == NULL) {
    return;
  }
  size_t length = name->length - start;
  char* raw = malloc(length + 1);
  memcpy(raw, name->value + start, length + 1);
  size_t* close = malloc(length * sizeof(*close));
  size_t* stack = malloc(length * sizeof(*stack));
  size_t depth = 0;
  for (size_t i = 0; i < length; i++) {
    if (raw[i] == kCXXMarkOpen) {
      stack[depth++] = i;
    } else if (raw[i] == kCXXMarkClose) {
      assert(depth > 0);
      close[stack[--depth]] = i;
    }
  }
  assert(depth == 0);
  free(stack);
  name->length = start;
  name->value[start] = '\0';
  CXXNameCompressor compressor = {raw, close, name, NULL, 0, 0};
  CompressCXXRange(&compressor, 0, length);
  free(compressor.candidates);
  free(close);
  free(raw);
}

static void AppendCXXDecimal(String* out, size_t value) {
  char digits[20];
  size_t start = sizeof(digits);
  do {
    digits[--start] = (char)('0' + value % 10);
    value /= 10;
  } while (value != 0);
  StringAppendSegment(out, digits + start, sizeof(digits) - start);
}

static bool IsCXXIdentifierChar(unsigned char ch) {
  return isalnum(ch) || ch == '_';
}

static void AppendCXXNameComponent(String* out, const char* name) {
  if (strncmp(name, "operator", 8) == 0) {
    const char* op_encoding = CXXOperatorEncoding(name);
    if (op_encoding != NULL) {
      StringAppend(out, op_encoding);
      return;
    }
  }
  size_t length = 0;
  bool needs_sanitizing = false;
  for (; name[length] != '\0'; length++) {
    if (!IsCXXIdentifierChar((unsigned char)name[length])) {
      needs_sanitizing = true;
    }
  }
  AppendCXXDecimal(out, length);
  if (!needs_sanitizing) {
    StringAppendSegment(out, name, length);
    return;
  }
  for (size_t i = 0; i < length; i++) {
    unsigned char ch = (unsigned char)name[i];
    StringAppendChar(out, IsCXXIdentifierChar(ch) ? (char)ch : '_');
  }
}

static bool CXXNamespaceIsStd(Namespace* ns) {
  return ns != NULL && ns->parent != NULL && ns->parent->parent == NULL &&
         strcmp(ns->name.value, "std") == 0;
}

// Each namespace prefix, from out[chain_start] on, is a candidate; std is not.
static void AppendCXXNestedNamespaceComponents(String* out, size_t chain_start,
                                               Namespace* ns) {
  if (ns == NULL || ns->parent == NULL) {
    return;
  }
  AppendCXXNestedNamespaceComponents(out, chain_start, ns->parent);
  if (ns->name.length == 0) {
    return;
  }
  if (CXXNamespaceIsStd(ns)) {
    StringAppend(out, kCXXStdMark);
    return;
  }
  AppendCXXNameComponent(out, ns->name.value);
  CXXMarkCandidate(out, chain_start);
}

static void AppendCXXTypeEncoding(String* out, TypeRecord* type);
static void AppendCXXTaggedTypeName(String* out, Symbol* tag_symbol,
                                    String* tag_name, Struct* str);
static Namespace* CXXStructNamespace(Struct* str);
static void AppendCXXStructNameComponents(String* out, size_t chain_start,
                                          Struct* str);
static Struct* CXXLocalClassRoot(Struct* str);
static void AppendCXXLocalNamePrefix(String* out, Struct* local);
static void AppendCXXLocalNameDiscriminator(String* out, Struct* local);

static void AppendCXXVendorObjectExpression(String* out, const char* prefix,
                                            String* key) {
  if (key != NULL) {
    CompressCXXMangledName(key, 0);
  }
  String encoded;
  StringInit(&encoded, prefix);
  for (size_t i = 0; key != NULL && i < key->length; i++) {
    StringPrintf(&encoded, "%02x", (unsigned char)key->value[i]);
  }
  StringAppendChar(out, 'u');
  StringPrintf(out, "%zu", encoded.length);
  StringAppendString(out, &encoded);
  StringDestruct(&encoded);
}

static void AppendCXXTemplateObjectValue(String* out, ASTNode* initializer,
                                         TypeRecord* type) {
  if (initializer == NULL) {
    StringAppend(out, "Li0E");
    return;
  }
  if (initializer->op == AST_OP(expr_init)) {
    initializer = ((ExpressionInitializerASTNode*)initializer)->expr;
  }
  if (initializer != NULL && initializer->op == AST_OP(designated_init)) {
    DesignatedInitializerASTNode* designated =
        (DesignatedInitializerASTNode*)initializer;
    String key;
    StringInit(&key, "");
    for (size_t i = 0; designated->designators != NULL &&
                       i < designated->designators->length; i++) {
      Designator* designator = designated->designators->value.p[i];
      if (designator == NULL) {
        StringAppend(&key, "?");
      } else if (designator->designator_type == kDesignatorArray) {
        StringPrintf(&key, "A%d;", designator->value.array_index);
      } else if (designator->designator_type == kDesignatorStruct) {
        StructMember* member =
            designator->is_resolved_member
                ? designator->value.struct_member : NULL;
        if (member != NULL) {
          StringPrintf(&key, "M%zu;", member->index);
        } else if (designator->value.struct_member_name != NULL) {
          StringAppend(&key, "N");
          StringAppendString(&key, designator->value.struct_member_name);
          StringAppendChar(&key, ';');
        }
      }
    }
    AppendCXXTemplateObjectValue(
        &key, designated->init,
        designated->init != NULL && designated->init->type != NULL
            ? designated->init->type : type);
    AppendCXXVendorObjectExpression(
        out, "dave_designated_object_", &key);
    StringDestruct(&key);
    return;
  }
  if (initializer != NULL && initializer->op == AST_OP(braced_init)) {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)initializer;
    StringAppend(out, "tl");
    AppendCXXTypeEncoding(out, type);
    for (size_t i = 0; braced->initializers != NULL &&
                       i < braced->initializers->length; i++) {
      ASTNode* child = braced->initializers->value.p[i];
      TypeRecord* child_type = child != NULL && child->type != NULL
                                   ? child->type
                                   : type;
      if (child != NULL && child->op == AST_OP(expr_init) &&
          ((ExpressionInitializerASTNode*)child)->expr != NULL) {
        child_type = ((ExpressionInitializerASTNode*)child)->expr->type;
      }
      AppendCXXTemplateObjectValue(out, child, child_type);
    }
    StringAppendChar(out, 'E');
    return;
  }
  if (initializer != NULL && initializer->op == AST_OP(address)) {
    ASTNode* operand = ((UnaryASTNode*)initializer)->sub;
    if (operand != NULL && operand->op == AST_OP(identifier) &&
        ((IdentifierASTNode*)operand)->symbol != NULL) {
      Symbol* symbol = ((IdentifierASTNode*)operand)->symbol;
      StringAppend(out, "adL");
      if (SymbolHasAsmName(symbol)) {
        StringAppend(out, SymbolAsmName(symbol));
      } else {
        StringAppend(out, "_Z");
        AppendCXXNameComponent(out, symbol->name.value);
      }
      StringAppendChar(out, 'E');
      return;
    }
  }
  if (initializer != NULL && initializer->op == AST_OP(fnumber)) {
    ConstantASTNode* constant = (ConstantASTNode*)initializer;
    StringAppendChar(out, 'L');
    AppendCXXTypeEncoding(out, initializer->type != NULL
                                  ? initializer->type : type);
    if (TypeUsesFloat32Representation(initializer->type)) {
      float value = (float)constant->value.fvalue;
      uint32_t bits;
      memcpy(&bits, &value, sizeof(bits));
      StringPrintf(out, "%08x", (unsigned)bits);
    } else {
      double value = constant->value.fvalue;
      uint64_t bits;
      memcpy(&bits, &value, sizeof(bits));
      StringPrintf(out, "%016llx", (unsigned long long)bits);
    }
    StringAppendChar(out, 'E');
    return;
  }
  if (initializer != NULL && initializer->op == AST_OP(number)) {
    ConstantASTNode* constant = (ConstantASTNode*)initializer;
    long long value = constant->value.ivalue;
    StringAppendChar(out, 'L');
    AppendCXXTypeEncoding(out, initializer->type != NULL
                                  ? initializer->type : type);
    if (value < 0) {
      StringPrintf(out, "n%lld", -value);
    } else {
      StringPrintf(out, "%lld", value);
    }
    StringAppendChar(out, 'E');
    return;
  }
  String key;
  StringInit(&key, "");
  if (ConstexprObjectInitializerTemplateKey(type, initializer, &key)) {
    AppendCXXVendorObjectExpression(out, "dave_object_value_", &key);
    StringDestruct(&key);
    return;
  }
  StringDestruct(&key);
  StringAppend(out, "u16dave_object_value");
}

Symbol* GetCXXTemplateParameterObject(TemplateArgument* argument) {
  if (argument == NULL || argument->type == NULL ||
      TemplateArgumentExtraOf(argument)->object_initializer == NULL) {
    return NULL;
  }
  String name;
  StringInit(&name, "_ZTA");
  StringAppendChar(&name, 'X');
  AppendCXXTemplateObjectValue(
      &name, TemplateArgumentExtraOf(argument)->object_initializer,
      argument->type);
  StringAppendChar(&name, 'E');
  CompressCXXMangledName(&name, 0);
  Symbol* symbol = NULL;
  for (size_t i = 0; compiler != NULL &&
                     i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariable* existing =
        compiler->initialized_static_variables.value.p[i];
    if (existing != NULL && existing->symbol != NULL &&
        strcmp(SymbolAsmName(existing->symbol), name.value) == 0) {
      symbol = existing->symbol;
      break;
    }
  }
  if (symbol == NULL) {
    TypeRecord* type = TypeRecordCopy(argument->type);
    SetQualifiers(type, GetQualifiers(type) | kQualConst);
    symbol = NewSymbol(name.value, type, STO(static));
    symbol->flags.invented = true;
    symbol->flags.is_defined = true;
    symbol->flags.is_weak = true;
    symbol->flags.is_constexpr = true;
    SymbolSetAsmName(symbol, &name);
    CompilerRegisterTemplateParameterObject(
        symbol,
        ASTNodeClone(TemplateArgumentExtraOf(argument)->object_initializer,
                     IdentityCloneNode, NULL, NULL));
  }
  StringDestruct(&name);
  return symbol;
}

// A non-type argument's type is mangled without top-level cv-qualifiers:
// `Add<kFront>` with `static constexpr EdgeType kFront` names the same
// specialization as `Add<edge_type>`.
static void AppendCXXUnqualifiedTypeEncoding(String* out, TypeRecord* type) {
  if (type == NULL) {
    AppendCXXTypeEncoding(out, type);
    return;
  }
  TypeRecord unqualified = TypeRecordValue(type);
  SetQualifiers(&unqualified,
                GetQualifiers(&unqualified) & ~(kQualConst | kQualVolatile));
  AppendCXXTypeEncoding(out, &unqualified);
}

static void AppendCXXTemplateNonTypeArgument(String* out,
                                             TemplateArgument* arg) {
  TemplateValueKind kind = TemplateArgumentConcreteValueKind(arg);
  if (kind == kTemplateValueIntegral || kind == kTemplateValueNone) {
    int64_t int_value = arg->int_value;
    StringAppendChar(out, 'L');
    if (arg->type != NULL) {
      AppendCXXUnqualifiedTypeEncoding(out, arg->type);
    } else {
      StringAppendChar(out, 'i');
    }
    if (int_value < 0) {
      StringAppendChar(out, 'n');
      StringAppendUInt64(out, UINT64_C(0) - (uint64_t)int_value);
    } else {
      StringAppendUInt64(out, (uint64_t)int_value);
    }
    StringAppendChar(out, 'E');
    return;
  }
  if (kind == kTemplateValueNull) {
    if (arg->type != NULL && TypeIsNullPointer(arg->type)) {
      StringAppend(out, "LDnE");
    } else {
      StringAppendChar(out, 'L');
      AppendCXXUnqualifiedTypeEncoding(out, arg->type);
      StringAppend(out, "0E");
    }
    return;
  }
  if (kind == kTemplateValueObject) {
    StringAppendChar(out, 'X');
    AppendCXXTemplateObjectValue(
        out, TemplateArgumentExtraOf(arg)->object_initializer, arg->type);
    StringAppendChar(out, 'E');
    return;
  }
  Symbol* symbol = kind == kTemplateValueMemberPointer &&
                           TemplateArgumentExtraOf(arg)->member_function != NULL
                       ? TemplateArgumentExtraOf(arg)->member_function
                       : TemplateArgumentExtraOf(arg)->value_symbol;
  if (symbol == NULL) {
    StringAppend(out, "LDnE");
    return;
  }
  if (kind == kTemplateValueMemberPointer) {
    StringAppend(out, "XadL");
  } else {
    StringAppendChar(out, 'L');
  }
  if (kind == kTemplateValueMemberPointer && !SymbolHasAsmName(symbol) &&
      arg->type != NULL) {
    Struct* owner = TypeMemberPointerClass(arg->type);
    Struct* local = CXXLocalClassRoot(owner);
    StringAppend(out, "_Z");
    if (local != NULL) {
      AppendCXXLocalNamePrefix(out, local);
    }
    CXXOpenNestedName(out);
    size_t chain_start = out->length;
    if (local == NULL) {
      AppendCXXNestedNamespaceComponents(out, chain_start,
                                         CXXStructNamespace(owner));
    }
    AppendCXXStructNameComponents(out, chain_start, owner);
    AppendCXXNameComponent(out, symbol->name.value);
    CXXCloseNestedName(out);
    if (local != NULL) {
      AppendCXXLocalNameDiscriminator(out, local);
    }
  } else if (SymbolHasAsmName(symbol)) {
    StringAppend(out, SymbolAsmName(symbol));
  } else {
    StringAppend(out, "_Z");
    AppendCXXNameComponent(out, symbol->name.value);
  }
  StringAppendChar(out, 'E');
  if (kind == kTemplateValueMemberPointer) {
    StringAppendChar(out, 'E');
  }
}

static void AppendCXXTemplateTemplateArgument(String* out,
                                              TemplateArgument* arg) {
  if (arg == NULL) {
    return;
  }
  if (arg->template_parameter_index >= 0) {
    size_t start = out->length;
    StringAppendChar(out, 'T');
    if (arg->template_parameter_index > 0) {
      StringPrintf(out, "%d", arg->template_parameter_index - 1);
    }
    StringAppendChar(out, '_');
    CXXMarkCandidate(out, start);
    return;
  }
  Symbol* symbol = TemplateArgumentExtraOf(arg)->template_symbol;
  if (symbol == NULL) {
    StringAppend(out, "Ut0_");
    return;
  }
  if (SymbolExtraOf(symbol)->alias_template != NULL) {
    AppendCXXTaggedTypeName(out, symbol, &symbol->name, NULL);
    return;
  }
  Struct* str =
      symbol->type != NULL && TypeIsStructOrUnion(symbol->type)
          ? symbol->type->info.struct_info : NULL;
  AppendCXXTaggedTypeName(out, symbol, &symbol->name, str);
}

static void AppendCXXTemplateArgumentVector(String* out, Vector* args) {
  if (args == NULL) {
    return;
  }
  StringAppendChar(out, 'I');
  for (size_t i = 0; i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if (arg->pack_arguments != NULL) {
      for (size_t j = 0; j < arg->pack_arguments->length; j++) {
        TemplateArgument* element = arg->pack_arguments->value.p[j];
        if (element == NULL) {
          continue;
        }
        if (element->kind == kTemplateParameterType) {
          AppendCXXTypeEncoding(out, element->type);
        } else if (element->kind == kTemplateParameterTemplate) {
          AppendCXXTemplateTemplateArgument(out, element);
        } else {
          AppendCXXTemplateNonTypeArgument(out, element);
        }
      }
      continue;
    }
    if (arg->kind == kTemplateParameterType) {
      AppendCXXTypeEncoding(out, arg->type);
    } else if (arg->kind == kTemplateParameterTemplate) {
      AppendCXXTemplateTemplateArgument(out, arg);
    } else {
      AppendCXXTemplateNonTypeArgument(out, arg);
    }
  }
  StringAppendChar(out, 'E');
}

static Namespace* CXXStructNamespace(Struct* str) {
  if (str == NULL) {
    return NULL;
  }
  if (str->lexical_parent != NULL) {
    return CXXStructNamespace(str->lexical_parent);
  }
  return str->tag_symbol != NULL ? str->tag_symbol->namespace_ : NULL;
}

static bool CXXStructIsLocalClass(Struct* str) {
  return str->lexical_parent == NULL && str->access_enclosing_function != NULL &&
         (str->tag_symbol == NULL || !str->tag_symbol->flags.invented);
}

// The local class that `str` is, or is nested in, or NULL.
static Struct* CXXLocalClassRoot(Struct* str) {
  while (str != NULL && str->lexical_parent != NULL) {
    str = str->lexical_parent;
  }
  return str != NULL && CXXStructIsLocalClass(str) ? str : NULL;
}

// Entities that are local to this translation unit although their declarations
// would otherwise give them external linkage ([basic.link]): members of a class
// in an unnamed namespace, of a lambda's closure type, or of a local class of a
// function with internal linkage, and every specialization whose arguments name
// such a type.  Their mangled names are spelled the same in every translation
// unit (`__anonymous_namespace_0`, `__invented__N`), so emitting them as weak
// definitions merges unrelated entities from different objects, or from a
// shared library and the program that loads it.

enum { kCXXTranslationUnitLocalMaxDepth = 32 };

static bool CXXStructIsTranslationUnitLocalAt(Struct* str, int depth);
static bool CXXSymbolIsTranslationUnitLocalAt(Symbol* symbol, int depth);

static bool CXXNamespaceIsUnnamed(Namespace* ns) {
  for (; ns != NULL; ns = ns->parent) {
    if (ns->is_anonymous) {
      return true;
    }
  }
  return false;
}

static bool CXXTypeIsTranslationUnitLocalAt(TypeRecord* type, int depth) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    switch (t->declarator) {
      case kDeclMemberPointer:
        if (CXXStructIsTranslationUnitLocalAt(t->info.struct_info, depth)) {
          return true;
        }
        break;
      case kDeclFunction:
        for (size_t i = 0; i < t->info.function.prototype.length; i++) {
          Symbol* formal = t->info.function.prototype.value.p[i];
          if (formal != NULL &&
              CXXTypeIsTranslationUnitLocalAt(formal->type, depth)) {
            return true;
          }
        }
        break;
      case kDeclPrimitive:
        if (TypeIsStructOrUnion(t)) {
          return CXXStructIsTranslationUnitLocalAt(t->info.struct_info, depth);
        }
        if (TypeIsEnum(t) && t->info.enum_info != NULL) {
          Enum* e = t->info.enum_info;
          return CXXStructIsTranslationUnitLocalAt(e->lexical_parent, depth) ||
                 (e->lexical_parent == NULL && e->tag_symbol != NULL &&
                  CXXNamespaceIsUnnamed(e->tag_symbol->namespace_));
        }
        return false;
      default:
        break;
    }
  }
  return false;
}

static bool CXXTemplateArgumentsAreTranslationUnitLocal(Vector* args,
                                                        int depth) {
  for (size_t i = 0; args != NULL && i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if (arg->pack_arguments != NULL) {
      if (CXXTemplateArgumentsAreTranslationUnitLocal(arg->pack_arguments,
                                                      depth)) {
        return true;
      }
      continue;
    }
    if (CXXTypeIsTranslationUnitLocalAt(arg->type, depth)) {
      return true;
    }
    Symbol* named = arg->kind == kTemplateParameterTemplate
                        ? TemplateArgumentExtraOf(arg)->template_symbol
                        : TemplateArgumentExtraOf(arg)->value_symbol;
    if (named != NULL && CXXSymbolIsTranslationUnitLocalAt(named, depth)) {
      return true;
    }
  }
  return false;
}

static bool CXXStructIsTranslationUnitLocalAt(Struct* str, int depth) {
  if (str == NULL || depth > kCXXTranslationUnitLocalMaxDepth) {
    return false;
  }
  for (Struct* s = str; s != NULL; s = s->lexical_parent) {
    if (s->is_closure) {
      return true;
    }
    TypeRecord* tag_type = s->tag_symbol != NULL ? s->tag_symbol->type : NULL;
    if (tag_type != NULL && tag_type->template_origin != NULL &&
        CXXTemplateArgumentsAreTranslationUnitLocal(tag_type->template_arguments,
                                                    depth + 1)) {
      return true;
    }
    if (s->lexical_parent != NULL) {
      continue;
    }
    if (CXXStructIsLocalClass(s)) {
      // A local class of an inline function is shared with the other
      // translation units that define the function.
      Symbol* function = s->access_enclosing_function;
      TypeRecord* func = function->type;
      return (func != NULL && TypeIsFunction(func) &&
              !func->info.function.is_inline &&
              func->info.function.cxx_member_owner == NULL &&
              StorageIs(function->storage, STO(static))) ||
             CXXSymbolIsTranslationUnitLocalAt(function, depth + 1);
    }
    return s->tag_symbol != NULL &&
           CXXNamespaceIsUnnamed(s->tag_symbol->namespace_);
  }
  return false;
}

static bool CXXSymbolIsTranslationUnitLocalAt(Symbol* symbol, int depth) {
  if (symbol == NULL || symbol->type == NULL || symbol->flags.is_c_linkage ||
      depth > kCXXTranslationUnitLocalMaxDepth) {
    return false;
  }
  if (CXXNamespaceIsUnnamed(symbol->namespace_)) {
    return true;
  }
  if (!TypeIsFunction(symbol->type)) {
    return CXXStructIsTranslationUnitLocalAt(
        SymbolExtraOf(symbol)->static_data_member_class, depth + 1);
  }
  TypeRecord* func = symbol->type;
  if (func->info.function.template_origin != NULL &&
      CXXTemplateArgumentsAreTranslationUnitLocal(func->template_arguments,
                                                  depth + 1)) {
    return true;
  }
  return CXXStructIsTranslationUnitLocalAt(func->info.function.cxx_member_owner,
                                           depth + 1);
}

bool CXXStructIsTranslationUnitLocal(Struct* str) {
  return CompilerIsCXX() && CXXStructIsTranslationUnitLocalAt(str, 0);
}

bool CXXTypeIsTranslationUnitLocal(TypeRecord* type) {
  return CompilerIsCXX() && CXXTypeIsTranslationUnitLocalAt(type, 0);
}

bool SymbolIsTranslationUnitLocal(Symbol* symbol) {
  return CompilerIsCXX() && CXXSymbolIsTranslationUnitLocalAt(symbol, 0);
}

void SymbolGiveTranslationUnitLocalLinkage(Symbol* symbol) {
  if (symbol != NULL && !StorageIs(symbol->storage, STO(static)) &&
      SymbolIsTranslationUnitLocal(symbol)) {
    symbol->storage = (symbol->storage & ~STO(extern)) | STO(static);
    symbol->flags.is_weak = false;
  }
}

void CXXGiveMembersTranslationUnitLocalLinkage(Struct* str) {
  if (!CompilerIsCXX() || str == NULL) {
    return;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || !member->is_member_function) {
      continue;
    }
    for (StructMember* overload = member; overload != NULL;
         overload = overload->overload_next) {
      SymbolGiveTranslationUnitLocalLinkage(overload->symbol);
    }
  }
}

// Opens the Itanium <local-name> of an entity in local class `local`:
// `Z <function encoding> E`.  A copy of a function template's local class
// rebuilt for particular arguments is named by its function's name and those
// arguments instead, since its function symbol may still be the pattern.
static void AppendCXXLocalNamePrefix(String* out, Struct* local) {
  Symbol* function = local->access_enclosing_function;
  const char* asm_name = SymbolAsmName(function);
  if (compiler->prepend_underscore && asm_name[0] == '_') {
    asm_name++;
  }
  StringAppendChar(out, 'Z');
  if (local->local_class_arguments == NULL &&
      strncmp(asm_name, "_Z", 2) == 0) {
    StringAppend(out, asm_name + 2);
  } else {
    AppendCXXNameComponent(out, SymbolAsmNameOrName(function));
    if (local->local_class_arguments != NULL) {
      AppendCXXTemplateArgumentVector(out, local->local_class_arguments);
    }
  }
  StringAppendChar(out, 'E');
}

// Closes a <local-name>: `_<n>` for n < 10, else `__<n>_`, numbering the
// second same-named local class of a function 0.
static void AppendCXXLocalNameDiscriminator(String* out, Struct* local) {
  int index = local->local_class_discriminator - 1;
  if (index < 0) {
    return;
  }
  StringPrintf(out, index < 10 ? "_%d" : "__%d_", index);
}

// The class's name within its namespace, or within its function for a local
// class (whose <local-name> callers open and close).  Each prefix from
// out[chain_start] on, and each template prefix, is a candidate.
static void AppendCXXStructNameComponents(String* out, size_t chain_start,
                                          Struct* str) {
  if (str == NULL) {
    return;
  }
  if (str->lexical_parent != NULL) {
    AppendCXXStructNameComponents(out, chain_start, str->lexical_parent);
  }
  if (str->tag_name != NULL) {
    TypeRecord* tag_type =
        str->tag_symbol != NULL ? str->tag_symbol->type : NULL;
    if (tag_type != NULL && tag_type->template_origin != NULL) {
      AppendCXXNameComponent(out, tag_type->template_origin->name.value);
      CXXMarkCandidate(out, chain_start);
      AppendCXXTemplateArgumentVector(out, tag_type->template_arguments);
    } else {
      AppendCXXNameComponent(out, str->tag_name->value);
    }
    CXXMarkCandidate(out, chain_start);
  }
}

static void AppendCXXUnqualifiedName(String* out, Symbol* symbol) {
  TypeRecord* func = symbol->type;
  Struct* owner = func->info.function.cxx_member_owner;
  if (func->info.function.is_constructor) {
    if (owner == NULL || owner->tag_name == NULL) {
      AppendCXXNameComponent(out, symbol->name.value);
    }
    // An inheriting constructor is `CI1 <base class>`, so it never collides
    // with a constructor of the same parameter types declared by the class.
    Symbol* inherited =
        FunctionExtraOf(&func->info.function)->inherited_constructor;
    Struct* base = inherited != NULL && inherited->type != NULL &&
                           TypeIsFunction(inherited->type)
                       ? inherited->type->info.function.cxx_member_owner
                       : NULL;
    if (base != NULL && base->tag_symbol != NULL &&
        base->tag_symbol->type != NULL) {
      StringAppend(out, "CI1");
      AppendCXXTypeEncoding(out, base->tag_symbol->type);
      return;
    }
    StringAppend(out, "C1");
    return;
  }
  if (func->info.function.is_destructor) {
    if (owner == NULL || owner->tag_name == NULL) {
      AppendCXXNameComponent(out, symbol->name.value);
    }
    StringAppend(out, "D1");
    return;
  }
  AppendCXXNameComponent(out, symbol->name.value);
}

static bool CXXNameNeedsNestedEncoding(Symbol* symbol) {
  return symbol->namespace_ != NULL ||
         symbol->type->info.function.cxx_member_owner != NULL;
}

static void AppendCXXName(String* out, Symbol* symbol) {
  Struct* owner = symbol->type->info.function.cxx_member_owner;
  if (!CXXNameNeedsNestedEncoding(symbol)) {
    AppendCXXUnqualifiedName(out, symbol);
    return;
  }

  // A member function of a class that lives in a namespace must carry that
  // namespace in its mangled name.  Compiler-synthesised special members set
  // symbol->namespace_ directly, but user-declared members only record their
  // owning class, so fall back to the class tag symbol's namespace (as
  // SymbolSetCXXDataAsmName does for static data members).
  Namespace* ns = symbol->namespace_;
  if (ns == NULL && owner != NULL) {
    ns = CXXStructNamespace(owner);
  }
  Struct* local = owner != NULL ? CXXLocalClassRoot(owner) : NULL;
  if (local != NULL) {
    AppendCXXLocalNamePrefix(out, local);
    ns = NULL;
  }

  if (owner == NULL && CXXNamespaceIsStd(ns)) {
    StringAppend(out, kCXXStdMark);
    AppendCXXUnqualifiedName(out, symbol);
    return;
  }
  CXXOpenNestedName(out);
  if (symbol->type->info.function.has_explicit_object_parameter) {
    StringAppendChar(out, 'H');
  } else {
    if (symbol->type->info.function.is_volatile_member) {
      StringAppendChar(out, 'V');
    }
    if (symbol->type->info.function.is_const_member) {
      StringAppendChar(out, 'K');
    }
    if (symbol->type->info.function.ref_qualifier == kCXXRefQualifierLValue) {
      StringAppendChar(out, 'R');
    } else if (symbol->type->info.function.ref_qualifier ==
               kCXXRefQualifierRValue) {
      StringAppendChar(out, 'O');
    }
  }
  size_t chain_start = out->length;
  AppendCXXNestedNamespaceComponents(out, chain_start, ns);
  if (owner != NULL) {
    AppendCXXStructNameComponents(out, chain_start, owner);
  }
  AppendCXXUnqualifiedName(out, symbol);
  CXXCloseNestedName(out);
  if (local != NULL) {
    AppendCXXLocalNameDiscriminator(out, local);
  }
}

// Mangles a class/union/enum type name.  A type that lives in a namespace must
// use the Itanium nested-name form (`N <namespace-components> <tag> E`) so
// that, e.g., a parameter of type `ns::tag` encodes as `N2ns3tagE` rather than
// the unqualified `3tag`; `std::nothrow_t` takes the unscoped `St9nothrow_t`.
// Types at global scope keep the bare `<length><name>` component.
static void AppendCXXTaggedTypeName(String* out, Symbol* tag_symbol,
                                    String* tag_name, Struct* str) {
  size_t start = out->length;
  Struct* local = str != NULL ? CXXLocalClassRoot(str) : NULL;
  if (local != NULL) {
    AppendCXXLocalNamePrefix(out, local);
    if (str != local) {
      CXXOpenNestedName(out);
    }
    AppendCXXStructNameComponents(out, out->length, str);
    if (str != local) {
      CXXCloseNestedName(out);
    }
    AppendCXXLocalNameDiscriminator(out, local);
    CXXMarkCandidate(out, start);
    return;
  }
  Namespace* ns = str != NULL ? CXXStructNamespace(str)
                              : tag_symbol != NULL ? tag_symbol->namespace_ : NULL;
  bool nested = ns != NULL || (str != NULL && str->lexical_parent != NULL);
  // `std::X` is the unscoped `St X`.
  if (CXXNamespaceIsStd(ns) && (str == NULL || str->lexical_parent == NULL)) {
    StringAppend(out, kCXXStdMark);
    nested = false;
  }
  if (nested) {
    CXXOpenNestedName(out);
  }
  size_t chain_start = nested ? out->length : start;
  if (nested) {
    AppendCXXNestedNamespaceComponents(out, chain_start, ns);
  }
  if (str != NULL) {
    AppendCXXStructNameComponents(out, chain_start, str);
  } else {
    AppendCXXNameComponent(out, tag_name->value);
    CXXMarkCandidate(out, chain_start);
  }
  if (nested) {
    CXXCloseNestedName(out);
  }
}

// Mangles an enumeration.  An enum declared in a class body (`Foo::Type`) is
// the nested name `N <namespace> <class> <enum> E`; without the class two
// enums with the same tag in different classes share one mangled name, so a
// function template instantiated for one is reused for the other.
static void AppendCXXEnumTypeName(String* out, Enum* e) {
  Struct* parent = e->lexical_parent;
  if (parent == NULL || CXXLocalClassRoot(parent) != NULL) {
    AppendCXXTaggedTypeName(out, e->tag_symbol, e->tag_name, NULL);
    return;
  }
  Namespace* ns = CXXStructNamespace(parent);
  CXXOpenNestedName(out);
  size_t chain_start = out->length;
  AppendCXXNestedNamespaceComponents(out, chain_start, ns);
  AppendCXXStructNameComponents(out, chain_start, parent);
  AppendCXXNameComponent(out, e->tag_name->value);
  CXXMarkCandidate(out, chain_start);
  CXXCloseNestedName(out);
}

// `basic_string<char, ...>` named while basic_string is only forward-declared
// is a copy of the primary template's type carrying the arguments (see
// InstantiateSimpleClassTemplateImpl).  Its struct is the primary pattern, so
// the arguments live only on the type record.
static bool CXXTypeIsDeferredTemplateId(TypeRecord* type) {
  Struct* str = type->info.struct_info;
  Symbol* origin = type->template_origin;
  return origin != NULL && type->template_arguments != NULL &&
         str->is_template && origin->type != NULL &&
         TypeIsStructOrUnion(origin->type) &&
         origin->type->info.struct_info == str &&
         strcmp(origin->name.value, str->tag_name->value) == 0;
}

static void AppendCXXDeferredTemplateIdName(String* out, TypeRecord* type) {
  size_t start = out->length;
  Struct* str = type->info.struct_info;
  Struct* local = CXXLocalClassRoot(str);
  Namespace* ns = local != NULL ? NULL : CXXStructNamespace(str);
  if (local != NULL) {
    AppendCXXLocalNamePrefix(out, local);
  }
  bool nested = ns != NULL || str->lexical_parent != NULL;
  if (CXXNamespaceIsStd(ns) && str->lexical_parent == NULL) {
    StringAppend(out, kCXXStdMark);
    nested = false;
  }
  if (nested) {
    CXXOpenNestedName(out);
  }
  size_t chain_start = nested || local != NULL ? out->length : start;
  if (nested) {
    AppendCXXNestedNamespaceComponents(out, chain_start, ns);
  }
  if (str->lexical_parent != NULL) {
    AppendCXXStructNameComponents(out, chain_start, str->lexical_parent);
  }
  AppendCXXNameComponent(out, type->template_origin->name.value);
  CXXMarkCandidate(out, chain_start);
  AppendCXXTemplateArgumentVector(out, type->template_arguments);
  CXXMarkCandidate(out, chain_start);
  if (nested) {
    CXXCloseNestedName(out);
  }
  if (local != NULL) {
    AppendCXXLocalNameDiscriminator(out, local);
    CXXMarkCandidate(out, start);
  }
}

static bool AppendCXXUnqualifiedTypeBody(String* out, TypeRecord* type);

// The parameter types of `func` from `first` on, without their top-level
// cv-qualifiers, which are not part of the function type.  No parameters is
// `v` and a trailing ellipsis `z`.
static void AppendCXXBareFunctionParameters(String* out, TypeRecord* func,
                                            size_t first) {
  Vector* prototype = &func->info.function.prototype;
  if (prototype->length <= first && !func->info.function.varargs) {
    StringAppendChar(out, 'v');
    return;
  }
  for (size_t i = first; i < prototype->length; i++) {
    Symbol* formal = prototype->value.p[i];
    AppendCXXUnqualifiedTypeEncoding(out, formal->type);
  }
  if (func->info.function.varargs) {
    StringAppendChar(out, 'z');
  }
}

// The function type of a pointer to member function carries the member's cv-
// and ref-qualifiers.  The class is part of its type for substitution, and
// the whole member pointer is the only candidate that can repeat it, so it
// takes a table entry nothing refers to (Itanium ABI 5.1.8, as Clang does).
static void AppendCXXMemberFunctionType(String* out, TypeRecord* func) {
  if (func->info.function.is_volatile_member) {
    StringAppendChar(out, 'V');
  }
  if (func->info.function.is_const_member) {
    StringAppendChar(out, 'K');
  }
  StringAppendChar(out, 'F');
  AppendCXXTypeEncoding(out, func->next);
  AppendCXXBareFunctionParameters(out, func, 0);
  if (func->info.function.ref_qualifier == kCXXRefQualifierLValue) {
    StringAppendChar(out, 'R');
  } else if (func->info.function.ref_qualifier == kCXXRefQualifierRValue) {
    StringAppendChar(out, 'O');
  }
  StringAppendChar(out, 'E');
  StringAppend(out, kCXXSlotMark);
}

// Every type but a builtin one is a substitution candidate.
static void AppendCXXTypeEncoding(String* out, TypeRecord* type) {
  if (type == NULL) {
    StringAppendChar(out, 'v');
    return;
  }
  size_t start = out->length;
  bool qualified = TypeIsConst(type) || TypeIsVolatile(type);
  if (TypeIsVolatile(type)) {
    StringAppendChar(out, 'V');
  }
  if (TypeIsConst(type)) {
    StringAppendChar(out, 'K');
  }
  size_t body = out->length;
  if (AppendCXXUnqualifiedTypeBody(out, type)) {
    CXXMarkCandidate(out, body);
  }
  if (qualified) {
    CXXMarkCandidate(out, start);
  }
}

// Returns true when the encoding of a compound type was written: one that is
// a candidate but does not mark itself.
static bool AppendCXXUnqualifiedTypeBody(String* out, TypeRecord* type) {
  switch (type->declarator) {
    case kDeclPointer:
      StringAppendChar(out, 'P');
      AppendCXXTypeEncoding(out, type->next);
      return true;
    case kDeclReference:
      StringAppendChar(out, 'R');
      AppendCXXTypeEncoding(out, type->next);
      return true;
    case kDeclRValueReference:
      StringAppendChar(out, 'O');
      AppendCXXTypeEncoding(out, type->next);
      return true;
    case kDeclMemberPointer: {
      StringAppendChar(out, 'M');
      Struct* owner = type->info.struct_info;
      if (owner != NULL && owner->tag_name != NULL) {
        AppendCXXTaggedTypeName(out, owner->tag_symbol, owner->tag_name, owner);
      } else {
        StringAppendChar(out, 'v');
      }
      if (type->next != NULL && type->next->declarator == kDeclFunction) {
        AppendCXXMemberFunctionType(out, type->next);
      } else {
        AppendCXXTypeEncoding(out, type->next);
      }
      return true;
    }
    case kDeclArray:
      // Itanium ABI array encoding is `A <bound> _ <element>`.  Encoding an
      // array as a pointer aliases `T(&)[N]` with `T*&`, which can make template
      // instantiation caching emit one specialization while a call references
      // the other.
      StringAppendChar(out, 'A');
      if (!type->info.array.is_flexible && !type->info.array.is_vla &&
          !type->info.array.is_placeholder_vla &&
          !type->info.array.is_dependent_bound) {
        StringAppendInt64(out, type->info.array.size.fixed);
      }
      StringAppendChar(out, '_');
      AppendCXXTypeEncoding(out, type->next);
      return true;
    case kDeclVector:
      // Itanium ABI fixed-length vector encoding.
      StringAppend(out, "Dv");
      StringAppendInt64(out, type->info.array.size.fixed);
      StringAppendChar(out, '_');
      AppendCXXTypeEncoding(out, type->next);
      return true;
    case kDeclFunction:
      StringAppendChar(out, 'F');
      AppendCXXTypeEncoding(out, type->next);
      AppendCXXBareFunctionParameters(out, type, 0);
      StringAppendChar(out, 'E');
      return true;
    case kDeclPrimitive:
      break;
  }

  // Enumerations carry the underlying integer's type bits, so this check has
  // to precede TypeIsInt / TypeIsLong / the other integer encodings.
  // Otherwise `forward<Enum&>` and `forward<int&>` share one mangled name
  // and the later call is wired to the earlier specialization.
  if (TypeIsEnum(type) && type->info.enum_info != NULL &&
      type->info.enum_info->tag_name != NULL) {
    AppendCXXEnumTypeName(out, type->info.enum_info);
  } else if (TypeIsVoid(type)) {
    StringAppendChar(out, 'v');
  } else if (TypeIsNullPointer(type)) {
    StringAppend(out, "Dn");
  } else if (TypeIsBitInt(type)) {
    StringAppend(out, TypeIsUnsigned(type) ? "DU" : "DB");
    StringAppendInt64(out, type->bit_width);
    StringAppendChar(out, '_');
  } else if (TypeIsBool(type)) {
    StringAppendChar(out, 'b');
  } else if (TypeIsReflection(type)) {
    StringAppend(out, "u17__reflection_type");
  } else if (TypeIsChar8(type)) {
    StringAppend(out, "Du");
  } else if (TypeIsChar16(type)) {
    StringAppend(out, "Ds");
  } else if (TypeIsChar32(type)) {
    StringAppend(out, "Di");
  } else if (TypeIsChar(type)) {
    // char, signed char and unsigned char are three distinct types whatever
    // the signedness of plain char.
    StringAppendChar(out, (type->type & kTypeUnsigned) != 0 ? 'h'
                          : (type->type & kTypeSigned) != 0 ? 'a'
                                                            : 'c');
  } else if (TypeIsShort(type)) {
    StringAppendChar(out, TypeIsUnsigned(type) ? 't' : 's');
  } else if (TypeIsInt128(type)) {
    StringAppendChar(out, TypeIsUnsigned(type) ? 'o' : 'n');
  } else if (TypeIsWchar(type)) {
    StringAppendChar(out, 'w');
  } else if (TypeIsLongLong(type)) {
    StringAppend(out, TypeIsUnsigned(type) ? "y" : "x");
  } else if (TypeIsLong(type)) {
    StringAppendChar(out, TypeIsUnsigned(type) ? 'm' : 'l');
  } else if (TypeIsInt(type)) {
    StringAppendChar(out, TypeIsUnsigned(type) ? 'j' : 'i');
  } else if (TypeIsFloat32(type)) {
    StringAppend(out, "DF32_");
  } else if (TypeIsFloat64(type)) {
    StringAppend(out, "DF64_");
  } else if (TypeIsFloat(type)) {
    StringAppendChar(out, 'f');
  } else if (TypeIsDouble(type)) {
    StringAppendChar(out, 'd');
  } else if (TypeIsLongDouble(type)) {
    StringAppendChar(out, 'e');
  } else if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
             type->info.struct_info->tag_name != NULL) {
    if (CXXTypeIsDeferredTemplateId(type)) {
      AppendCXXDeferredTemplateIdName(out, type);
      return false;
    }
    AppendCXXTaggedTypeName(out, type->info.struct_info->tag_symbol,
                            type->info.struct_info->tag_name,
                            type->info.struct_info);
  } else {
    StringAppendChar(out, 'v');
  }
  return false;
}

void AppendCXXMangledTypeName(String* out, TypeRecord* type) {
  size_t start = out->length;
  AppendCXXTypeEncoding(out, type);
  CompressCXXMangledName(out, start);
}

static void AppendCXXFunctionParameterTypes(String* out, Symbol* symbol) {
  TypeRecord* func = symbol->type;
  bool has_implicit_this =
      func->info.function.prototype.length > 0 &&
      strcmp(((Symbol*)func->info.function.prototype.value.p[0])->name.value,
             "this") == 0;
  AppendCXXBareFunctionParameters(out, func, has_implicit_this ? 1 : 0);
}

static void AppendCXXTemplateArguments(String* out, Symbol* symbol) {
  TypeRecord* func = symbol->type;
  if (!TypeIsFunction(func) ||
      func->info.function.template_origin == NULL ||
      func->template_arguments == NULL) {
    return;
  }
  StringAppendChar(out, 'I');
  for (size_t i = 0; i < func->template_arguments->length; i++) {
    TemplateArgument* arg = func->template_arguments->value.p[i];
    if (arg->pack_arguments != NULL) {
      for (size_t j = 0; j < arg->pack_arguments->length; j++) {
        TemplateArgument* element = arg->pack_arguments->value.p[j];
        if (element->kind == kTemplateParameterType) {
          AppendCXXTypeEncoding(out, element->type);
        } else if (element->kind == kTemplateParameterTemplate) {
          AppendCXXTemplateTemplateArgument(out, element);
        } else {
          AppendCXXTemplateNonTypeArgument(out, element);
        }
      }
      continue;
    }
    if (arg->kind == kTemplateParameterType) {
      AppendCXXTypeEncoding(out, arg->type);
    } else if (arg->kind == kTemplateParameterTemplate) {
      AppendCXXTemplateTemplateArgument(out, arg);
    } else {
      AppendCXXTemplateNonTypeArgument(out, arg);
    }
  }
  StringAppendChar(out, 'E');
}

static bool TypeIsNonDeducedForm(TypeRecord* type) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    if (TypeDependentOf(t)->dependent_member_name != NULL ||
        TypeDependentOf(t)->dependent_decltype_expr != NULL) {
      return true;
    }
  }
  return false;
}

// Specializations of `f(V<T>, V<T>)` and `f(V<T>, type_identity_t<V<T>>)`
// substitute to the same parameter types, so the parameters the primary
// template declares in a non-deduced context are recorded in a vendor suffix.
static void AppendCXXNonDeducedParameterSuffix(String* out, Symbol* symbol) {
  TypeRecord* func = symbol->type;
  if (!TypeIsFunction(func) || func->info.function.template_origin == NULL) {
    return;
  }
  TypeRecord* primary = func->info.function.template_origin->type;
  if (primary == NULL || !TypeIsFunction(primary)) {
    return;
  }
  Vector* prototype = &primary->info.function.prototype;
  bool any = false;
  for (size_t i = 0; i < prototype->length && !any; i++) {
    Symbol* formal = prototype->value.p[i];
    any = formal != NULL && TypeIsNonDeducedForm(formal->type);
  }
  if (!any) {
    return;
  }
  StringAppend(out, ".nd");
  for (size_t i = 0; i < prototype->length; i++) {
    Symbol* formal = prototype->value.p[i];
    StringAppendChar(out, formal != NULL && TypeIsNonDeducedForm(formal->type)
                              ? 'n'
                              : 'd');
  }
}

void SymbolSetCXXMangledAsmName(Symbol* symbol) {
  if (symbol != NULL) {
    symbol->asm_name_deferred = false;
  }
  if (!CXXSymbolShouldMangle(symbol)) {
    return;
  }
  String mangled;
  StringInit(&mangled, NULL);
  if (compiler->prepend_underscore) {
    StringAppendChar(&mangled, '_');
  }
  StringAppend(&mangled, "_Z");
  AppendCXXModuleIdentityMangling(&mangled, symbol);
  AppendCXXName(&mangled, symbol);
  AppendCXXTemplateArguments(&mangled, symbol);
  AppendCXXFunctionParameterTypes(&mangled, symbol);
  AppendCXXNonDeducedParameterSuffix(&mangled, symbol);
  CompressCXXMangledName(&mangled, 0);
  StoreAsmName(symbol, mangled.value);
  StringDestruct(&mangled);
  // The cached target name derives from asm_name_; drop it so it is
  // recomputed.
  SymbolSetCachedTargetName(symbol, NULL);
}

void SymbolDeferCXXMangledAsmName(Symbol* symbol) {
  if (CXXSymbolShouldMangle(symbol)) {
    symbol->asm_name_deferred = true;
  }
}

void SymbolMaterializeDeferredAsmName(Symbol* symbol) {
  SymbolSetCXXMangledAsmName(symbol);
}

void SymbolSetAsmName(Symbol* symbol, String* name) {
  symbol->asm_name_deferred = false;
  StoreAsmName(symbol, name->value);
}

void SymbolSetAsmNameCString(Symbol* symbol, const char* name) {
  symbol->asm_name_deferred = false;
  StoreAsmName(symbol, name);
}

void SymbolClearAsmName(Symbol* symbol) {
  symbol->asm_name_deferred = false;
  StoreAsmName(symbol, NULL);
}

void SymbolSetCXXDataAsmName(Symbol* symbol, Struct* owner) {
  if (!CompilerIsCXX() || symbol == NULL || SymbolHasAsmName(symbol) ||
      symbol->flags.is_c_linkage) {
    return;
  }

  String mangled;
  StringInit(&mangled, NULL);
  if (compiler->prepend_underscore) {
    StringAppendChar(&mangled, '_');
  }
  StringAppend(&mangled, "_Z");
  AppendCXXModuleIdentityMangling(&mangled, symbol);

  Namespace* ns = symbol->namespace_;
  if (ns == NULL && owner != NULL && owner->tag_symbol != NULL) {
    ns = owner->tag_symbol->namespace_;
  }
  Struct* local = owner != NULL && owner->tag_name != NULL
                      ? CXXLocalClassRoot(owner)
                      : NULL;
  if (local != NULL) {
    AppendCXXLocalNamePrefix(&mangled, local);
    ns = NULL;
  }

  bool has_owner = owner != NULL && owner->tag_name != NULL;
  bool nested = ns != NULL || has_owner;
  if (!has_owner && CXXNamespaceIsStd(ns)) {
    StringAppend(&mangled, kCXXStdMark);
    nested = false;
  }
  if (nested) {
    CXXOpenNestedName(&mangled);
    size_t chain_start = mangled.length;
    AppendCXXNestedNamespaceComponents(&mangled, chain_start, ns);
    if (has_owner) {
      // A static member of an out-of-line nested class belongs to the complete
      // class scope (`Api::_Internal::member`), not merely the innermost class.
      // Omitting lexical parents aliases identically named members of sibling
      // nested classes.
      AppendCXXStructNameComponents(&mangled, chain_start, owner);
    }
    AppendCXXNameComponent(&mangled, symbol->name.value);
    CXXCloseNestedName(&mangled);
    if (local != NULL) {
      AppendCXXLocalNameDiscriminator(&mangled, local);
    }
  } else {
    AppendCXXNameComponent(&mangled, symbol->name.value);
  }

  CompressCXXMangledName(&mangled, 0);
  StoreAsmName(symbol, mangled.value);
  StringDestruct(&mangled);
  // The cached target name derives from asm_name_; drop it so it is
  // recomputed.
  SymbolSetCachedTargetName(symbol, NULL);
}

Symbol* SymbolClone(Symbol* sym) {
  Symbol* new_sym = NewSymbol(sym->name.value, sym->type, sym->storage);
  new_sym->flags = sym->flags;
  new_sym->cxx_linkage = sym->cxx_linkage;
  new_sym->module_identity = sym->module_identity;
  new_sym->usage_info = sym->usage_info;
  new_sym->value = sym->value;
  new_sym->stack_offset = sym->stack_offset;
  new_sym->lexical_scope = sym->lexical_scope;
  new_sym->lambda_capture_by_reference =
      sym->lambda_capture_by_reference;
  new_sym->overload_next = NULL;
  new_sym->is_constexpr_representable = sym->is_constexpr_representable;
  new_sym->requires_ast_constexpr = sym->requires_ast_constexpr;
  new_sym->is_structured_binding_object = sym->is_structured_binding_object;
  new_sym->location = sym->location;
  new_sym->template_parameter_index = sym->template_parameter_index;
  new_sym->namespace_ = sym->namespace_;
  new_sym->member_lookup_class = sym->member_lookup_class;
  // The concept body, variable and alias template bodies, local class names
  // and import backup are not cloned.
  const SymbolExtra* from = sym->extra;
  if (from != NULL) {
    SymbolExtra* to = SymbolMutableExtra(new_sym);
    to->alias_target = from->alias_target;
    to->default_argument =
        ASTNodeClone(from->default_argument, IdentityCloneNode, NULL, NULL);
    to->constexpr_initializer = ASTNodeClone(from->constexpr_initializer,
                                             IdentityCloneNode, NULL, NULL);
    to->associated_constraint =
        ConceptsCloneConstraint(from->associated_constraint);
    to->lambda_capture_source = from->lambda_capture_source;
    to->anonymous_union_host = from->anonymous_union_host;
    to->anonymous_union_member_offset = from->anonymous_union_member_offset;
    to->alignment = from->alignment;
    to->constexpr_reference_scope = from->constexpr_reference_scope;
    to->template_template_parameters =
        TemplateParameterVectorCopy(from->template_template_parameters);
    to->template_template_parameter_kind =
        from->template_template_parameter_kind;
    to->dependent_value_template_parameter_index =
        from->dependent_value_template_parameter_index;
    to->structured_binding_pack_size = from->structured_binding_pack_size;
    to->static_data_member_class = from->static_data_member_class;
    to->static_data_member_pattern = from->static_data_member_pattern;
    to->static_data_member_template_arguments =
        TemplateArgumentVectorCopy(from->static_data_member_template_arguments);
    to->static_data_member_template_definition =
        from->static_data_member_template_definition;
  }
  StoreAsmName(new_sym, SymbolAsmName(sym));
  SymbolSetAttributeCopies(new_sym, sym->attributes_);
  return new_sym;
}

bool SymbolHasAttribute(Symbol* symbol, const char* attribute) {
  return AttributeListHas(SymbolAttributes(symbol), attribute);
}

Attribute* SymbolFindAttribute(Symbol* symbol, const char* attribute) {
  return AttributeListFind(SymbolAttributes(symbol), attribute);
}

bool SymbolHasWeakBinding(Symbol* symbol) {
  return symbol != NULL && symbol->flags.is_weak;
}

ValueState SymbolInitialValueState(Symbol* symbol) {
  if (symbol == NULL) {
    return kValueStateValid;
  }
  if (SymbolHasAttribute(symbol, "indeterminate")) {
    return kValueStateIndeterminate;
  }
  if (CompilerCXXAtLeast(kLanguageStandardCXX26) &&
      symbol->flags.is_block_scope && !symbol->flags.is_argument &&
      (symbol->storage == STO(implicit) ||
       StorageIs(symbol->storage, STO(auto)) ||
       StorageIs(symbol->storage, STO(register)))) {
    return kValueStateErroneous;
  }
  return kValueStateIndeterminate;
}

static const char* storages[] = {
  "",
  "auto ",
  "static ",
  "typedef ",
  "extern ",
  "register ",
  "assembler ",
  "__thread ",
};

void SymbolPrintDetails(Symbol* sym, bool with_function_body, FILE* fp) {
  String storage;
  StringInit(&storage, "");
  for (int i = 0; i < 32; i++) {
    if (StorageIs(sym->storage, 1<<i)) {
      if (1<<i == STO(thread)) {
        StringAppend(&storage, CompilerIsCXX() ? "thread_local " : "__thread ");
      } else {
        StringAppend(&storage, storages[i]);
      }
    }
  }
 
  fprintf(fp, "%s: %s", sym->name.value, storage.value);
  TypeRecordPrintDetails(sym->type, with_function_body, fp);
  StringDestruct(&storage);
}

void SymbolPrint(Symbol* sym, FILE* fp) { SymbolPrintDetails(sym, false, fp); }

void SymbolSetType(Symbol* symbol, struct TypeRecord* type) {
  if (symbol->type == type) {
    // Already set
    return;
  }
  if (symbol->type != NULL) {
    TypeRecordDelete(symbol->type);
  }
  symbol->type = type;
  TypeRecordIncRef(type);
}

// Every distinct combination ever set; a translation unit has only a handful.
// Records live for the process because symbols and their clones share them.
static Vector module_identities;
static bool module_identities_initialized = false;

static char* CopyModuleIdentityName(const char* name) {
  size_t length = strlen(name);
  char* copy = malloc(length + 1);
  memcpy(copy, name, length + 1);
  return copy;
}

void SymbolSetModuleIdentity(Symbol* symbol, const char* owning_module_name,
                             const char* owning_module_partition,
                             const char* import_source_module) {
  const char* name = owning_module_name != NULL ? owning_module_name : "";
  const char* partition =
      owning_module_partition != NULL ? owning_module_partition : "";
  const char* source = import_source_module != NULL ? import_source_module : "";
  if (name[0] == '\0' && partition[0] == '\0' && source[0] == '\0') {
    symbol->module_identity = NULL;
    return;
  }
  if (!module_identities_initialized) {
    VectorInit(&module_identities);
    module_identities_initialized = true;
  }
  for (size_t i = 0; i < module_identities.length; i++) {
    const SymbolModuleIdentity* existing = VectorGet(&module_identities, i);
    if (strcmp(existing->owning_module_name, name) == 0 &&
        strcmp(existing->owning_module_partition, partition) == 0 &&
        strcmp(existing->import_source_module, source) == 0) {
      symbol->module_identity = existing;
      return;
    }
  }
  SymbolModuleIdentity* identity = malloc(sizeof(SymbolModuleIdentity));
  identity->owning_module_name = CopyModuleIdentityName(name);
  identity->owning_module_partition = CopyModuleIdentityName(partition);
  identity->import_source_module = CopyModuleIdentityName(source);
  VectorAppend(&module_identities, identity);
  symbol->module_identity = identity;
}
