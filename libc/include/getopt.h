#ifndef davecc_getopt_h
#define davecc_getopt_h

#ifdef __cplusplus
extern "C" {
#endif

#define no_argument 0
#define required_argument 1
#define optional_argument 2

struct option {
  const char* name;
  int has_arg;
  int* flag;
  int val;
};

extern char* optarg;
extern int optind, opterr, optopt;

/* Stops at the first operand, as POSIX requires. */
int getopt(int argc, char* const argv[], const char* optstring);

/* These move operands after the options, as GNU does, unless `optstring`
   starts with '+' or '-' or POSIXLY_CORRECT is set.  Setting `optind` to 0
   starts a new scan. */
int getopt_long(int argc, char* const argv[], const char* optstring,
                const struct option* longopts, int* longindex);
int getopt_long_only(int argc, char* const argv[], const char* optstring,
                     const struct option* longopts, int* longindex);

#ifdef __cplusplus
}
#endif

#endif
