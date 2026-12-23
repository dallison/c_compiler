#ifndef davecc_dlfcn_h
#define davecc_dlfcn_h

#if defined(__DAVECC_NATIVE_DARWIN__)
/* Values of the host libSystem dyld. */
#define RTLD_LAZY 0x1
#define RTLD_NOW 0x2
#define RTLD_LOCAL 0x4
#define RTLD_GLOBAL 0x8
#define RTLD_NOLOAD 0x10
#define RTLD_NODELETE 0x80
#define RTLD_FIRST 0x100
#define RTLD_NEXT ((void*)-1)
#define RTLD_DEFAULT ((void*)-2)
#define RTLD_SELF ((void*)-3)
#define RTLD_MAIN_ONLY ((void*)-5)
#else
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_NOLOAD 4
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL 0
#define RTLD_NODELETE 0x1000
#define RTLD_NEXT ((void*)-1)
#define RTLD_DEFAULT ((void*)0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

void* dlopen(const char* path, int mode);
void* dlsym(void* handle, const char* symbol);
int dlclose(void* handle);
char* dlerror(void);

typedef struct dl_info {
  const char* dli_fname;
  void* dli_fbase;
  const char* dli_sname;
  void* dli_saddr;
} Dl_info;

int dladdr(const void* address, Dl_info* info);

#define RTLD_DI_LINKMAP 2
int dlinfo(void* handle, int request, void* info);
void* dlvsym(void* handle, const char* symbol, const char* version);

#ifdef __cplusplus
}
#endif

#endif
