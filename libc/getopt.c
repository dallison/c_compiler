//
//  getopt.c
//  c_compiler
//

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char* optarg;
int optind = 1;
int opterr = 1;
int optopt = '?';

// The next character to read in a group such as `-abc`, or NULL when the
// next option starts at argv[optind].
static const char* next_char;

// True when the caller wants a missing argument reported as ':'.
static int WantsColon(const char* optstring) {
  if (*optstring == '+' || *optstring == '-') {
    optstring++;
  }
  return *optstring == ':';
}

static int ReportsErrors(const char* optstring) {
  return opterr && !WantsColon(optstring);
}

static const char* FindShortOption(const char* optstring, char c) {
  if (*optstring == '+' || *optstring == '-') {
    optstring++;
  }
  if (c == ':' || c == ';' || c == '\0') {
    return NULL;
  }
  return strchr(optstring, c);
}

static int IsOption(const char* arg) {
  return arg[0] == '-' && arg[1] != '\0';
}

static int ParseShortOption(int argc, char* const argv[],
                            const char* optstring) {
  char c = *next_char++;
  int at_end = *next_char == '\0';
  const char* spec = FindShortOption(optstring, c);
  if (spec == NULL) {
    optopt = (unsigned char)c;
    if (ReportsErrors(optstring)) {
      fprintf(stderr, "%s: invalid option -- '%c'\n", argv[0], c);
    }
    if (at_end) {
      optind++;
      next_char = NULL;
    }
    return '?';
  }
  if (spec[1] != ':') {
    if (at_end) {
      optind++;
      next_char = NULL;
    }
    return (unsigned char)c;
  }
  // The argument is the rest of this word, or else the next word.
  const char* rest = next_char;
  next_char = NULL;
  optind++;
  if (!at_end) {
    optarg = (char*)rest;
  } else if (spec[2] != ':') {
    if (optind >= argc) {
      optopt = (unsigned char)c;
      if (ReportsErrors(optstring)) {
        fprintf(stderr, "%s: option requires an argument -- '%c'\n", argv[0],
                c);
      }
      return WantsColon(optstring) ? ':' : '?';
    }
    optarg = argv[optind++];
  }
  return (unsigned char)c;
}

int getopt(int argc, char* const argv[], const char* optstring) {
  optarg = NULL;
  if (optind == 0) {
    optind = 1;
    next_char = NULL;
  }
  if (next_char == NULL) {
    if (optind >= argc || argv[optind] == NULL) {
      return -1;
    }
    if (!IsOption(argv[optind])) {
      if (optstring[0] == '-') {
        optarg = argv[optind++];
        return 1;
      }
      return -1;
    }
    if (strcmp(argv[optind], "--") == 0) {
      optind++;
      return -1;
    }
    next_char = argv[optind] + 1;
  }
  return ParseShortOption(argc, argv, optstring);
}

static int SameOption(const struct option* a, const struct option* b) {
  return a->has_arg == b->has_arg && a->flag == b->flag && a->val == b->val;
}

// Finds the option `name` spells in full or abbreviates.  `*ambiguous` is set
// when it abbreviates several different ones.
static const struct option* FindLongOption(const struct option* longopts,
                                           const char* name, size_t length,
                                           int* ambiguous) {
  const struct option* found = NULL;
  *ambiguous = 0;
  for (const struct option* opt = longopts; opt->name != NULL; opt++) {
    if (strncmp(opt->name, name, length) != 0) {
      continue;
    }
    if (opt->name[length] == '\0') {
      *ambiguous = 0;
      return opt;
    }
    if (found == NULL) {
      found = opt;
    } else if (!SameOption(found, opt)) {
      *ambiguous = 1;
    }
  }
  return found;
}

// Parses argv[optind], whose name starts after `dashes`.  Returns 0 with
// `*result` unset when a `-name` word should be read as short options.
static int ParseLongOption(int argc, char* const argv[], const char* optstring,
                           const struct option* longopts, int* longindex,
                           const char* dashes, int* result) {
  const char* name = argv[optind] + strlen(dashes);
  size_t length = strcspn(name, "=");
  const char* value = name[length] == '=' ? name + length + 1 : NULL;
  int ambiguous;
  const struct option* opt =
      FindLongOption(longopts, name, length, &ambiguous);
  int report = ReportsErrors(optstring);

  if (opt == NULL || ambiguous) {
    if (dashes[1] == '\0' && FindShortOption(optstring, name[0]) != NULL) {
      return 0;
    }
    if (report) {
      fprintf(stderr,
              ambiguous ? "%s: option '%s%s' is ambiguous\n"
                        : "%s: unrecognized option '%s%s'\n",
              argv[0], dashes, name);
    }
    optind++;
    optopt = 0;
    *result = '?';
    return 1;
  }

  optind++;
  if (value != NULL) {
    if (opt->has_arg == no_argument) {
      if (report) {
        fprintf(stderr, "%s: option '%s%s' doesn't allow an argument\n",
                argv[0], dashes, opt->name);
      }
      optopt = opt->val;
      *result = '?';
      return 1;
    }
    optarg = (char*)value;
  } else if (opt->has_arg == required_argument) {
    if (optind >= argc) {
      if (report) {
        fprintf(stderr, "%s: option '%s%s' requires an argument\n", argv[0],
                dashes, opt->name);
      }
      optopt = opt->val;
      *result = WantsColon(optstring) ? ':' : '?';
      return 1;
    }
    optarg = argv[optind++];
  }
  if (longindex != NULL) {
    *longindex = (int)(opt - longopts);
  }
  if (opt->flag != NULL) {
    *opt->flag = opt->val;
    *result = 0;
  } else {
    *result = opt->val;
  }
  return 1;
}

static int ParseLongOrShort(int argc, char* const argv[],
                            const char* optstring,
                            const struct option* longopts, int* longindex,
                            int long_only) {
  if (next_char == NULL && longopts != NULL && IsOption(argv[optind])) {
    const char* arg = argv[optind];
    const char* dashes = NULL;
    if (arg[1] == '-') {
      dashes = arg[2] != '\0' ? "--" : NULL;
    } else if (long_only && (arg[2] != '\0' ||
                             FindShortOption(optstring, arg[1]) == NULL)) {
      dashes = "-";
    }
    int result;
    if (dashes != NULL &&
        ParseLongOption(argc, argv, optstring, longopts, longindex, dashes,
                        &result)) {
      return result;
    }
  }
  return getopt(argc, argv, optstring);
}

static int GetoptLong(int argc, char* const argv[], const char* optstring,
                      const struct option* longopts, int* longindex,
                      int long_only) {
  optarg = NULL;
  if (optind == 0) {
    optind = 1;
    next_char = NULL;
  }
  if (optind >= argc || argv[optind] == NULL) {
    return -1;
  }
  int first_operand = optind;
  if (optstring[0] != '+' && optstring[0] != '-' &&
      getenv("POSIXLY_CORRECT") == NULL) {
    int next = optind;
    while (next < argc && argv[next] != NULL && !IsOption(argv[next])) {
      next++;
    }
    if (next >= argc || argv[next] == NULL) {
      return -1;
    }
    optind = next;
  }
  int first_option = optind;
  int result = ParseLongOrShort(argc, argv, optstring, longopts, longindex,
                                long_only);
  if (first_option > first_operand) {
    // Move the words just consumed in front of the operands skipped to reach
    // them.  Within a group such as `-ab` nothing is consumed until the end.
    char** words = (char**)argv;
    int consumed = optind - first_option;
    for (int i = 0; i < consumed; i++) {
      char* word = words[first_option + i];
      memmove(&words[first_operand + i + 1], &words[first_operand + i],
              (size_t)(first_option - first_operand) * sizeof(char*));
      words[first_operand + i] = word;
    }
    optind = first_operand + consumed;
  }
  return result;
}

int getopt_long(int argc, char* const argv[], const char* optstring,
                const struct option* longopts, int* longindex) {
  return GetoptLong(argc, argv, optstring, longopts, longindex, 0);
}

int getopt_long_only(int argc, char* const argv[], const char* optstring,
                     const struct option* longopts, int* longindex) {
  return GetoptLong(argc, argv, optstring, longopts, longindex, 1);
}
