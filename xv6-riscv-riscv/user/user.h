#define SBRK_ERROR ((char *)-1)

#define BLOCK_SIZE 4096

typedef unsigned long size_t;
typedef unsigned int uint;
typedef void kmem_cache_t;

struct stat;

// system calls
int fork(void);
int exit(int) __attribute__((noreturn));
int wait(int*);
int pipe(int*);
int write(int, const void*, int);
int read(int, void*, int);
int close(int);
int kill(int);
int exec(const char*, char**);
int open(const char*, int);
int mknod(const char*, short, short);
int unlink(const char*);
int fstat(int fd, struct stat*);
int link(const char*, const char*);
int mkdir(const char*);
int chdir(const char*);
int dup(int);
int getpid(void);
char* sys_sbrk(int,int);
int pause(int);
int uptime(void);

// ulib.c
int stat(const char*, struct stat*);
char* strcpy(char*, const char*);
void *memmove(void*, const void*, int);
char* strchr(const char*, char c);
int strcmp(const char*, const char*);
char* gets(char*, int max);
uint strlen(const char*);
void* memset(void*, int, uint);
int atoi(const char*);
int memcmp(const void *, const void *, uint);
void *memcpy(void *, const void *, uint);
char* sbrk(int);
char* sbrklazy(int);

// printf.c
void fprintf(int, const char*, ...) __attribute__ ((format (printf, 2, 3)));
void printf(const char*, ...) __attribute__ ((format (printf, 1, 2)));

// umalloc.c
void* malloc(uint);
void free(void*);


// Initialize the slab allocator
int kmem_init(void *space, int block_num);

// Cache management
void* kmem_cache_create(const char *name, int size, void (*ctor)(void *), void (*dtor)(void *));
int kmem_cache_shrink(void *cache);
void* kmem_cache_alloc(void *cache);
void kmem_cache_free(void *cache, void *obj);
void kmem_cache_destroy(void *cache);

// Allocate/free small buffers (general-purpose allocator)
void* kmalloc(int size);
void kfree(void *ptr);

// Cache introspection
void kmem_cache_info(void *cache);
int kmem_cache_error(void *cache);
