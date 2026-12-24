//
//  exit.c
//  c_compiler
//
//  Created by David Allison on 6/17/22.
//  Copyright © 2022 David Allison. All rights reserved.
//

#include <davecc_lifecycle.h>
#include <syscall.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#if defined(__DAVECC_DAVEOS__)
#include <davecc_rtld.h>
#endif

typedef struct ExitFunction {
  struct ExitFunction* next;
  union {
    void (*plain)(void);
    void (*cxx)(void*);
  } function;
  void* argument;
  void* dso;
  unsigned char has_argument;
} ExitFunction;

static ExitFunction* __davecc_exit_functions;
static ExitFunction* __davecc_quick_exit_functions;
static ExitFunction* pending_exit;
static ExitFunction* pending_quick_exit;
static unsigned char __davecc_exit_lock;

#if defined(__DAVECC_HAS_ATEXIT_LOCK__)
void __davecc_atexit_lock(unsigned char* lock);
void __davecc_atexit_unlock(unsigned char* lock);
#else
static void __davecc_atexit_lock(unsigned char* lock) {
  (void)lock;
}
static void __davecc_atexit_unlock(unsigned char* lock) {
  (void)lock;
}
#endif

static int RegisterExitFunction(ExitFunction* entry) {
  if (entry == NULL) {
    return -1;
  }
  __davecc_atexit_lock(&__davecc_exit_lock);
  entry->next = __davecc_exit_functions;
  __davecc_exit_functions = entry;
  __davecc_atexit_unlock(&__davecc_exit_lock);
  return 0;
}

int atexit(void (*p)(void)) {
  ExitFunction* entry = malloc(sizeof(ExitFunction));
  if (entry == NULL) {
    return -1;
  }
  entry->function.plain = p;
  entry->argument = NULL;
  entry->dso = NULL;
  entry->has_argument = 0;
  return RegisterExitFunction(entry);
}

int at_quick_exit(void (*p)(void)) {
  ExitFunction* entry = malloc(sizeof(ExitFunction));
  if (entry == NULL) {
    return -1;
  }
  entry->function.plain = p;
  entry->argument = NULL;
  entry->dso = NULL;
  entry->has_argument = 0;
  __davecc_atexit_lock(&__davecc_exit_lock);
  entry->next = __davecc_quick_exit_functions;
  __davecc_quick_exit_functions = entry;
  __davecc_atexit_unlock(&__davecc_exit_lock);
  return 0;
}

int __cxa_atexit(void (*p)(void*), void* argument, void* dso) {
  ExitFunction* entry = malloc(sizeof(ExitFunction));
  if (entry == NULL) {
    return -1;
  }
  entry->function.cxx = p;
  entry->argument = argument;
  entry->dso = dso;
  entry->has_argument = 1;
  return RegisterExitFunction(entry);
}

typedef struct {
  void* destructor;
  unsigned char* object;
  unsigned long count;
  unsigned long stride;
  unsigned char complete_object_argument;
} CXXDestructorContext;

static void RunCXXDestructors(void* argument) {
  CXXDestructorContext* context = argument;
  // Find one-past-the-last object by stepping, then destroy in reverse
  // order.  Stepping avoids a count*stride multiply, which would pull the
  // wide multiply runtime into every program with a static destructor.
  unsigned char* object = context->object;
  for (unsigned long i = 0; i < context->count; i++) {
    object += context->stride;
  }
  while (context->count != 0) {
    context->count--;
    object -= context->stride;
    if (context->complete_object_argument) {
      ((void (*)(void*, int))context->destructor)(object, 1);
    } else {
      ((void (*)(void*))context->destructor)(object);
    }
  }
  free(context);
}

int __davecc_cxa_atexit(void* destructor, void* object, unsigned long count,
                        unsigned long stride, int complete_object_argument) {
  CXXDestructorContext* context = malloc(sizeof(CXXDestructorContext));
  if (context == NULL) {
    return -1;
  }
  context->destructor = destructor;
  context->object = object;
  context->count = count;
  context->stride = stride;
  context->complete_object_argument = complete_object_argument != 0;
  if (__cxa_atexit(RunCXXDestructors, context, NULL) != 0) {
    free(context);
    return -1;
  }
  return 0;
}

/* Keep a batch visible to nested dlclose, but run registrations made during
 * that batch only after its original callbacks (the DaveCC exit order). */
static ExitFunction* TakeExitFunction(ExitFunction** pending,
                                      ExitFunction** registered, void* dso) {
  __davecc_atexit_lock(&__davecc_exit_lock);
  while (*pending != NULL && dso != NULL && (*pending)->dso != dso) {
    pending = &(*pending)->next;
  }
  if (*pending == NULL && dso == NULL) {
    *pending = *registered;
    *registered = NULL;
  } else if (*pending == NULL) {
    ExitFunction** tail = pending;
    while (*registered != NULL) {
      ExitFunction* entry = *registered;
      if (entry->dso == dso) {
        *registered = entry->next;
        entry->next = NULL;
        *tail = entry;
        tail = &entry->next;
      } else {
        registered = &entry->next;
      }
    }
  }
  ExitFunction* entry = *pending;
  if (entry != NULL) {
    *pending = entry->next;
  }
  __davecc_atexit_unlock(&__davecc_exit_lock);
  return entry;
}

static void InvokeExitFunction(ExitFunction* entry) {
  if (entry->has_argument) {
    entry->function.cxx(entry->argument);
  } else {
    entry->function.plain();
  }
  free(entry);
}

void __cxa_finalize(void* dso) {
  ExitFunction* entry;
  while ((entry = TakeExitFunction(&pending_exit, &__davecc_exit_functions,
                                   dso)) != NULL) {
    InvokeExitFunction(entry);
  }
}

#if defined(__DAVECC_DAVEOS__)
void __davecc_exit_fork_prepare(void) {
  __davecc_atexit_lock(&__davecc_exit_lock);
}

void __davecc_exit_fork_done(void) {
  __davecc_atexit_unlock(&__davecc_exit_lock);
}

static int ExitFunctionInRange(const ExitFunction* entry, uintptr_t start,
                               uintptr_t end) {
  uintptr_t owner = (uintptr_t)entry->dso;
  if (owner >= start && owner < end) {
    return 1;
  }
  if (entry->has_argument && entry->function.cxx == RunCXXDestructors) {
    /* The object belongs to the unloading image even when a dependency
     * supplies its destructor. */
    owner = (uintptr_t)((const CXXDestructorContext*)entry->argument)->object;
  } else {
    owner = entry->has_argument ? (uintptr_t)entry->function.cxx
                                : (uintptr_t)entry->function.plain;
  }
  return owner >= start && owner < end;
}

void __davecc_finalize_range(uintptr_t start, uintptr_t end) {
  ExitFunction** lists[] = {&pending_exit, &__davecc_exit_functions,
                            &pending_quick_exit, &__davecc_quick_exit_functions};
  for (;;) {
    ExitFunction* entry = NULL;
    size_t i;
    __davecc_atexit_lock(&__davecc_exit_lock);
    for (i = 0; i < sizeof(lists) / sizeof(lists[0]); ++i) {
      ExitFunction** link = lists[i];
      while (*link != NULL && !ExitFunctionInRange(*link, start, end)) {
        link = &(*link)->next;
      }
      entry = *link;
      if (entry != NULL) {
        *link = entry->next;
        break;
      }
    }
    __davecc_atexit_unlock(&__davecc_exit_lock);
    if (entry == NULL) {
      return;
    }
    if (i < 2) {
      InvokeExitFunction(entry);
    } else {
      free(entry); /* quick-exit callbacks never run on normal unload */
    }
  }
}
#endif

#if !defined(__DAVECC_HAS_ATEXIT_LOCK__)
void __davecc_finalize(void) {
  __cxa_finalize(NULL);
}
#endif

void exit(int status) {
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_rtld != NULL) __davecc_rtld->begin_exit();
#endif
  __davecc_run_fini();
  syscall(SYS_EXIT_CLEAN, status);
  _Exit(status);
}

void quick_exit(int status) {
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_rtld != NULL) __davecc_rtld->begin_exit();
#endif
  ExitFunction* entry;
  while ((entry = TakeExitFunction(&pending_quick_exit,
                                   &__davecc_quick_exit_functions, NULL)) != NULL) {
    InvokeExitFunction(entry);
  }
  _Exit(status);
}
