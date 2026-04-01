//
// Created by os on 2/5/26.
//

#include "riscv.h"
#include "param.h"
#include "defs.h"
#include "slab.h"
#include "spinlock.h"
#include "buddy.h"
#include <stddef.h>

#define KMALLOC_MIN (1 <<  5)
#define KMALLOC_MAX (1 << 17)

static kmem_cache_t *size_caches[18];

struct slab {
    void *mem; // pocetna adresa
    void *free; // lista free objekata
    int inuse; // broj objekata koji je zauzet
    int total; // ukupan kapacitet
    struct slab *next; // sledeci slab u kesu
};

struct kmem_cache_s { //kes
    const char *name;

    kernel_size_t obj_size;
    kernel_size_t slab_size;
    int objs_per_slab;

    void (*ctor)(void *);
    void (*dtor)(void *);

    struct slab *slabs_full;
    struct slab *slabs_partial;
    struct slab *slabs_empty;

    struct spinlock lock;
};

void kmem_init(void *space, int block_num)
{
	uint64 kspace = (uint64)space;
	if (kspace % BLOCK_SIZE)
	{
		kspace = ((kspace >> 12) << 12) + BLOCK_SIZE;
		space = (void*)kspace;
		block_num = block_num - 1;
	}
    buddy_init(space, block_num);
}

kmem_cache_t * kmem_cache_create(const char *name,kernel_size_t size,void (*ctor)(void *), void (*dtor)(void *))
{
    kmem_cache_t *cache;

    if (size == 0)
        panic("kmem_cache_create: zero-sized object");

    /* Objects must be able to store a free-list pointer */
    if (size < sizeof(void *))
        size = sizeof(void *);

    if (size > BLOCK_SIZE)
        panic("kmem_cache_create: object too large");

    cache = buddy_alloc(0);
    if (!cache)
    {
		panic("buddy alloc failed");
        return NULL;
	}

    memset(cache, 0, sizeof(*cache));

    cache->name = name;
    cache->obj_size = size < sizeof(void *) ? sizeof(void *) : size;
    cache->slab_size = BLOCK_SIZE;
    cache->objs_per_slab = BLOCK_SIZE / size;

    cache->ctor = ctor;
    cache->dtor = dtor;

    initlock(&cache->lock, "kmem_cache");

    return cache;
}



static struct slab *slab_create(kmem_cache_t *cache)
{
    struct slab *s;
    char *p;
    size_t obj_size = cache->obj_size;

    // Allocate memory for slab structure
    s = buddy_alloc(0);
    if (!s)
        return NULL;

    // Allocate memory for slab objects
    s->mem = buddy_alloc(0);
    if (!s->mem) {
        buddy_free(s, 0);
        return NULL;
    }

    s->inuse = 0;
    s->total = cache->slab_size / obj_size;
    s->next = NULL;

    // Build free list (stored **inside object memory**, but safe for constructor)
    p = (char *)s->mem;
    s->free = p;
    for (int i = 0; i < s->total - 1; i++) {
        *(void **)p = p + obj_size;
        p += obj_size;
    }
    *(void **)p = NULL;

    // Insert into empty list
    s->next = cache->slabs_empty;
    cache->slabs_empty = s;

    return s;
}




void *kmem_cache_alloc(kmem_cache_t *cache)
{
    struct slab *s;
    void *obj;

    acquire(&cache->lock);

    // Choose a slab
    if (cache->slabs_partial) {
        s = cache->slabs_partial;
    } else if (cache->slabs_empty) {
        s = cache->slabs_empty;
        cache->slabs_empty = s->next;
        s->next = cache->slabs_partial;
        cache->slabs_partial = s;
    } else {
        s = slab_create(cache);
        if (!s) {
            release(&cache->lock);
            return NULL;
        }
        // slab_create puts slab in empty → move to partial
        cache->slabs_empty = s->next;
        s->next = cache->slabs_partial;
        cache->slabs_partial = s;
    }

    // Allocate object
    obj = s->free;
    if (!obj)
        panic("kmem_cache_alloc: free list empty");

    s->free = *(void **)obj;
    s->inuse++;

    // Call constructor on **user pointer**, after reserving free-list space
    void *user_obj = obj; // same as obj here, can use offset if needed
    if (cache->ctor)
        cache->ctor(user_obj);

    // Move slab partial → full if needed
    if (s->inuse == s->total) {
        cache->slabs_partial = s->next;
        s->next = cache->slabs_full;
        cache->slabs_full = s;
    }

    release(&cache->lock);
    return obj; // return pointer safe for user
}



void kmem_cache_free(kmem_cache_t *cache, void *objp)
{
    struct slab *s = NULL;
    struct slab **pp;

    char *obj = (char *)objp;

    acquire(&cache->lock);

    // Find slab containing object
    for (pp = &cache->slabs_partial; *pp; pp = &(*pp)->next) {
        if (obj >= (char *)(*pp)->mem &&
            obj <  (char *)(*pp)->mem + cache->slab_size) {
            s = *pp;
            break;
        }
    }
    if (!s) {
        for (pp = &cache->slabs_full; *pp; pp = &(*pp)->next) {
            if (obj >= (char *)(*pp)->mem &&
                obj < (char *)(*pp)->mem + cache->slab_size) {
                s = *pp;
                break;
            }
        }
    }

    if (!s) {
        release(&cache->lock);
        panic("kmem_cache_free: invalid object");
    }

    // Call destructor
    if (cache->dtor)
        cache->dtor(obj);

    // Return object to free list
    *(void **)obj = s->free;
    s->free = obj;
    s->inuse--;

    // Move slab to correct list
    if (s->inuse == s->total - 1) {
        // full -> partial
        for (pp = &cache->slabs_full; *pp && *pp != s; pp = &(*pp)->next);
        if (*pp)
            *pp = s->next;

        s->next = cache->slabs_partial;
        cache->slabs_partial = s;
    }

    if (s->inuse == 0) {
        // partial -> empty
        for (pp = &cache->slabs_partial; *pp && *pp != s; pp = &(*pp)->next);
        if (*pp)
            *pp = s->next;

        s->next = cache->slabs_empty;
        cache->slabs_empty = s;
    }

    release(&cache->lock);
}

int kmem_cache_shrink(kmem_cache_t *cache) // smanjivanje memorije kojom kes raspolaze dealokacijom slobodnih slabova
{
    struct slab *s;
    int freed = 0;

    acquire(&cache->lock);

    while (cache->slabs_empty) { // dok ima slobodnih blokova oslobadjanje jednog po jednog
        s = cache->slabs_empty;
        cache->slabs_empty = s->next;

        buddy_free(s->mem, 0); // oslobadjanje memorije koju drzi slab i memorije odvojene za skladistenje structa slab-a
        buddy_free(s, 0);
        freed++;
    }

    release(&cache->lock);
    return freed;
}


void kmem_cache_destroy(kmem_cache_t *cache) // unistava kes ako je moguce, tj ako nema nijedan ne prazan slab
{
    kmem_cache_shrink(cache);

    if (cache->slabs_partial || cache->slabs_full)
        panic("kmem_cache_destroy: cache not empty");

    buddy_free(cache, 0);
}

static kernel_size_t round_pow2(kernel_size_t size) // funkcija za zaokruzivanje na prvi veci ili jednak stepen dvojke
{
    kernel_size_t s = KMALLOC_MIN;
    while (s < size)
        s <<= 1;
    return s;
}

void * slab_kmalloc(kernel_size_t size)
{
    kernel_size_t s;
    int idx;

    if (size == 0)
        return NULL;

    /* Large allocations bypass slabs */
    if (size > BLOCK_SIZE / 2) {
        int blocks = (size + BLOCK_SIZE - 1) / BLOCK_SIZE;
        int order = 0;
        while ((1 << order) < blocks)
            order++;
        return buddy_alloc(order);
    }

    s = round_pow2(size);

    if (s < sizeof(void *))
        s = sizeof(void *);

    if (s > KMALLOC_MAX)
        return NULL;

    idx = 0;
    while ((1UL << idx) < s)
        idx++;

    if (!size_caches[idx]) {
        char name[16];

        name[0] = 's';
        name[1] = 'i';
        name[2] = 'z';
        name[3] = 'e';
        name[4] = '-';

        kernel_size_t s2 = s;
        for (int i = 15; i >= 5; i--) {
            name[i] = (s2 % 10) + '0';
            s2 /= 10;
        }

        size_caches[idx] = kmem_cache_create(name, s, 0, 0);
        if (!size_caches[idx])
            return NULL;
    }

    return kmem_cache_alloc(size_caches[idx]);
}


static int cache_owns_object(kmem_cache_t *cache, void *obj)  // funkcija koja proverava da li dati objekat pripada datom kesu
{
    struct slab *s;

    for (s = cache->slabs_partial; s; s = s->next) //  prvo proveravamo da li objekat pripada nekom od polupunih slabova kesa
        if (obj >= s->mem && obj < (void*)((char *)s->mem + cache->slab_size))
            return 1;

    for (s = cache->slabs_full; s; s = s->next) // ukoliko ne pripada proveravamo da li objekat pripada nekom od punih slabova kesa
        if (obj >= s->mem && obj < (void*)((char *)s->mem + cache->slab_size))
            return 1;

    return 0;
}

void slab_kfree(const void *objp)
{
    for (int i = 0; i < 18; i++) {
        if (!size_caches[i])
            continue;

        if (cache_owns_object(size_caches[i], (void *)objp)) {
            kmem_cache_free(size_caches[i], (void *)objp);
            return;
        }
    }


    buddy_free((void *)objp, 0); // zasto se uvek freuje order 0, potencijalno PROBLEM
}



void kmem_cache_info(kmem_cache_t *cachep)
{
    int full = 0, partial = 0, empty = 0;
    struct slab *s;

    acquire(&cachep->lock);

    for (s = cachep->slabs_full; s; s = s->next)
        full++;

    for (s = cachep->slabs_partial; s; s = s->next)
        partial++;

    for (s = cachep->slabs_empty; s; s = s->next)
        empty++;

    printf("Cache %s:\n", cachep->name);
    printf("  Object size: %d bytes\n", cachep->obj_size);
	printf("  Slab size: %d bytes\n", cachep->slab_size);
    printf("  Slabs: full=%d partial=%d empty=%d\n",
           full, partial, empty);

    release(&cachep->lock);
}

int kmem_cache_error(kmem_cache_t *cachep)
{
    struct slab *s;

    acquire(&cachep->lock);

    for (s = cachep->slabs_full; s; s = s->next) {
        if (s->inuse != s->total) {
            release(&cachep->lock);
            return 1;
        }
    }

    for (s = cachep->slabs_partial; s; s = s->next) {
        if (s->inuse <= 0 || s->inuse >= s->total) {
            release(&cachep->lock);
            return 1;
        }
    }

    for (s = cachep->slabs_empty; s; s = s->next) {
        if (s->inuse != 0) {
            release(&cachep->lock);
            return 1;
        }
    }

    release(&cachep->lock);
    return 0;
}
