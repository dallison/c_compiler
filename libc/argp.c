// Minimal GNU argp for prebuilt Linux utilities. Compiled only into
// libcdaveos.so. Struct layouts match glibc aarch64.

#include <argp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const char* argp_program_version;
const char* argp_program_bug_address;
error_t argp_err_exit_status = 1;
FILE* argp_stdin;
FILE* argp_stdout;
FILE* argp_stderr;

static FILE* out_stream(const struct argp_state* state) {
  if (state != NULL && state->out_stream != NULL) return state->out_stream;
  if (argp_stdout != NULL) return argp_stdout;
  return stdout;
}

static FILE* err_stream(const struct argp_state* state) {
  if (state != NULL && state->err_stream != NULL) return state->err_stream;
  if (argp_stderr != NULL) return argp_stderr;
  return stderr;
}

void argp_state_help(const struct argp_state* state, FILE* stream,
                     unsigned flags) {
  const struct argp* argp = state != NULL ? state->root_argp : NULL;
  const struct argp_option* opt;
  if (stream == NULL) stream = stdout;
  if ((flags & ARGP_HELP_PRE_DOC) != 0 && argp != NULL && argp->doc != NULL) {
    fprintf(stream, "%s\n", argp->doc);
  }
  if ((flags & ARGP_HELP_SHORT_USAGE) != 0 || (flags & ARGP_HELP_LONG) != 0) {
    fprintf(stream, "Usage: %s [OPTION...]%s%s\n",
            state != NULL && state->name != NULL ? state->name : "program",
            argp != NULL && argp->args_doc != NULL ? " " : "",
            argp != NULL && argp->args_doc != NULL ? argp->args_doc : "");
  }
  if ((flags & ARGP_HELP_LONG) != 0 && argp != NULL && argp->options != NULL) {
    for (opt = argp->options; opt->name != NULL || opt->key != 0 || opt->doc != NULL;
         opt++) {
      if (opt->flags & OPTION_HIDDEN) continue;
      if (opt->name != NULL) {
        fprintf(stream, "  --%s", opt->name);
        if (opt->key > 0 && opt->key < 256) fprintf(stream, ", -%c", opt->key);
      } else if (opt->key > 0 && opt->key < 256) {
        fprintf(stream, "  -%c", opt->key);
      } else {
        continue;
      }
      if (opt->arg != NULL) fprintf(stream, " %s", opt->arg);
      if (opt->doc != NULL) fprintf(stream, "\t%s", opt->doc);
      fputc('\n', stream);
    }
  }
  if ((flags & ARGP_HELP_POST_DOC) != 0 && argp != NULL && argp->doc != NULL) {
    const char* post = strchr(argp->doc, '\v');
    if (post != NULL) fprintf(stream, "%s\n", post + 1);
  }
}

void argp_help(const struct argp* argp, FILE* stream, unsigned flags,
               char* name) {
  struct argp_state state;
  memset(&state, 0, sizeof state);
  state.root_argp = argp;
  state.name = name;
  state.out_stream = stream;
  argp_state_help(&state, stream, flags);
}

void argp_usage(const struct argp_state* state) {
  argp_state_help(state, err_stream(state),
                  ARGP_HELP_SHORT_USAGE | ARGP_HELP_SEE);
}

void argp_error(const struct argp_state* state, const char* fmt, ...) {
  va_list ap;
  FILE* stream = err_stream(state);
  if (state != NULL && state->name != NULL) fprintf(stream, "%s: ", state->name);
  va_start(ap, fmt);
  vfprintf(stream, fmt, ap);
  va_end(ap);
  fputc('\n', stream);
  argp_usage(state);
  exit(argp_err_exit_status);
}

void argp_failure(const struct argp_state* state, int status, int errnum,
                  const char* fmt, ...) {
  va_list ap;
  FILE* stream = err_stream(state);
  if (state != NULL && state->name != NULL) fprintf(stream, "%s: ", state->name);
  if (fmt != NULL) {
    va_start(ap, fmt);
    vfprintf(stream, fmt, ap);
    va_end(ap);
  }
  if (errnum != 0) fprintf(stream, ": %s", strerror(errnum));
  fputc('\n', stream);
  if (status != 0) exit(status);
}

static const struct argp_option* find_long(const struct argp* argp,
                                           const char* name, const char** arg) {
  const struct argp_option* opt;
  size_t nlen = strlen(name);
  const char* eq = strchr(name, '=');
  if (eq != NULL) nlen = (size_t)(eq - name);
  if (arg != NULL) *arg = eq != NULL ? eq + 1 : NULL;
  if (argp == NULL || argp->options == NULL) return NULL;
  for (opt = argp->options; opt->name != NULL || opt->key != 0 || opt->doc != NULL;
       opt++) {
    if (opt->name != NULL && strlen(opt->name) == nlen &&
        strncmp(opt->name, name, nlen) == 0) {
      return opt;
    }
  }
  return NULL;
}

static const struct argp_option* find_short(const struct argp* argp, int key) {
  const struct argp_option* opt;
  if (argp == NULL || argp->options == NULL) return NULL;
  for (opt = argp->options; opt->name != NULL || opt->key != 0 || opt->doc != NULL;
       opt++) {
    if (opt->key == key) return opt;
  }
  return NULL;
}

static error_t call_parser(const struct argp* argp, int key, char* arg,
                           struct argp_state* state) {
  if (argp != NULL && argp->parser != NULL) {
    return argp->parser(key, arg, state);
  }
  return ARGP_ERR_UNKNOWN;
}

error_t argp_parse(const struct argp* argp, int argc, char** argv,
                   unsigned flags, int* arg_index, void* input) {
  struct argp_state state;
  int i;
  error_t err;
  memset(&state, 0, sizeof state);
  state.root_argp = argp;
  state.argc = argc;
  state.argv = argv;
  state.flags = flags;
  state.input = input;
  state.name = argv != NULL && argv[0] != NULL ? argv[0] : (char*)"program";
  state.next = 1;
  (void)call_parser(argp, ARGP_KEY_INIT, NULL, &state);
  i = 1;
  while (i < argc) {
    char* cur = argv[i];
    if (cur == NULL) break;
    if ((flags & ARGP_PARSE_ARGV0) == 0 && i == 0) {
      i++;
      continue;
    }
    if (strcmp(cur, "--") == 0) {
      i++;
      break;
    }
    if (cur[0] == '-' && cur[1] == '-') {
      const char* value = NULL;
      const struct argp_option* opt = find_long(argp, cur + 2, &value);
      if (strcmp(cur, "--help") == 0) {
        argp_help(argp, out_stream(&state), ARGP_HELP_STD_HELP, state.name);
        exit(0);
      }
      if (strcmp(cur, "--usage") == 0) {
        argp_usage(&state);
        exit(0);
      }
      if (strcmp(cur, "--version") == 0 && argp_program_version != NULL) {
        fprintf(out_stream(&state), "%s\n", argp_program_version);
        exit(0);
      }
      if (opt == NULL) {
        if ((flags & ARGP_NO_ERRS) == 0) {
          argp_error(&state, "unrecognized option '%s'", cur);
        }
        return ARGP_ERR_UNKNOWN;
      }
      if (opt->arg != NULL && value == NULL && i + 1 < argc) {
        value = argv[++i];
      }
      err = call_parser(argp, opt->key, (char*)value, &state);
      if (err == ARGP_ERR_UNKNOWN && (flags & ARGP_NO_ERRS) == 0) {
        argp_error(&state, "option '--%s' refused", opt->name);
      }
      i++;
      continue;
    }
    if (cur[0] == '-' && cur[1] != '\0') {
      const char* p = cur + 1;
      while (*p != '\0') {
        const struct argp_option* opt = find_short(argp, (unsigned char)*p);
        char* value = NULL;
        if (opt == NULL) {
          if ((flags & ARGP_NO_ERRS) == 0) {
            argp_error(&state, "invalid option -- '%c'", *p);
          }
          return ARGP_ERR_UNKNOWN;
        }
        if (opt->arg != NULL) {
          if (p[1] != '\0') {
            value = (char*)p + 1;
            p = "";
          } else if (i + 1 < argc) {
            value = argv[++i];
          }
        }
        err = call_parser(argp, opt->key, value, &state);
        if (err != 0 && err != ARGP_ERR_UNKNOWN) return err;
        if (*p != '\0') p++;
      }
      i++;
      continue;
    }
    if ((flags & ARGP_NO_ARGS) != 0) break;
    err = call_parser(argp, ARGP_KEY_ARG, cur, &state);
    if (err == ARGP_ERR_UNKNOWN) break;
    i++;
  }
  state.next = i;
  while (i < argc) {
    err = call_parser(argp, ARGP_KEY_ARG, argv[i], &state);
    (void)err;
    i++;
  }
  (void)call_parser(argp, ARGP_KEY_END, NULL, &state);
  (void)call_parser(argp, ARGP_KEY_SUCCESS, NULL, &state);
  (void)call_parser(argp, ARGP_KEY_FINI, NULL, &state);
  if (arg_index != NULL) *arg_index = state.next;
  return 0;
}
