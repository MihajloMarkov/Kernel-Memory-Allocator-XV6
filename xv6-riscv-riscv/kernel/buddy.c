//
// Created by os on 2/3/26.
//


#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"
#include "buddy.h"
#include <stddef.h>



struct buddy_block {
    struct buddy_block *next;
};

static struct {
    struct spinlock lock;
    void *base;
    int max_order;
    struct buddy_block *free_list[MAX_ORDER + 1]; // slobodni blokovi odredjene velicine
} buddy;

static inline void *buddy_of(void *addr, int order) { // funkcija za nalazenje buddy-ja
    kernel_size_t offset = (char*)addr - (char*)buddy.base;
    kernel_size_t size = (1 << order) * BLOCK_SIZE;
    return (void *)((char*)buddy.base + (offset ^ size));
}

void buddy_init(void *space, int block_num) {
	//panic("buddy init");
    buddy.base = space;
    initlock(&buddy.lock, "buddy");

    buddy.max_order = 0;
    while ((1 << buddy.max_order) <= block_num) //trazenje velicine najveceg bloka
        buddy.max_order++;
    buddy.max_order--;

    for (int i = 0; i <= buddy.max_order; i++) //inicijalizacija liste slobodnih blokova
        buddy.free_list[i] = NULL;

    struct buddy_block *block = (struct buddy_block*)space;//pravljenje jednog bloka maksimalne velicine
    block->next = NULL;
    buddy.free_list[buddy.max_order] = block;
}

void* system_buddy_alloc(int order)
{
    int o;
    for (o = order; o <= buddy.max_order; o++) {//trazenje prvog slobodnog bloka koji je dovoljno velik
        if (buddy.free_list[o])
            break;
    }

    if (o > buddy.max_order) {// ako ne postoji vrati null
        return NULL;
    }

    struct buddy_block *block = buddy.free_list[o];
    buddy.free_list[o] = block->next;

    while (o > order) {// ukoliko je uzet preveliki blok, deli ga na manje delove dok se ne dobije odgovarajuci nprt 128 za 16, 128->64,64  64 ->32,32 ,32->16,16
        o--;
        struct buddy_block *buddy_block = (struct buddy_block*)((char*)block + (1 << o) * BLOCK_SIZE); //levi blok nastavljamo da koristimo , desni ide u free listu

        buddy_block->next = buddy.free_list[o];
        buddy.free_list[o] = buddy_block;
    }

    return (void*)block;
}

void *buddy_alloc(int order) {
    acquire(&buddy.lock);
	void *block = system_buddy_alloc(order);
	release(&buddy.lock);
	return block;
}


void buddy_free(void *addr, int order) {
    acquire(&buddy.lock);

    while (order < buddy.max_order) { //trazenje najveceg bloka koji mozemo da oslobodimo spajanjem slobodnih buddy-ja
        void *buddy_addr = buddy_of(addr, order); // nalazenje buddy-ja

        struct buddy_block **prev = &buddy.free_list[order];
        struct buddy_block *curr = buddy.free_list[order];
        int found = 0;

        while (curr) { // prolazenje kroz listu slobodnih blokova odredjenog reda i provera da li je neki od njih buddy naseg bloka
            if ((void*)curr == buddy_addr) {
                *prev = curr->next;  // izbacivanje buddyja iz liste slobodnih blokova tog reda
                found = 1;
                break;
            }
            prev = &curr->next;
            curr = curr->next;
        }
        if (!found) // ako nije nadjen buddy, ne mozemo napraviti veci slobodan blok, zavrsavamo pretragu
            break;
        if (buddy_addr < addr) // u suprotnom povecavamo red za 1 i nastavljamo pretragu
            addr = buddy_addr;
        order++;
    }
    struct buddy_block *block = (struct buddy_block*)addr;// dodavanje novog najveceg moguceg slobodnog bloka
    block->next = buddy.free_list[order];
    buddy.free_list[order] = block;

    release(&buddy.lock);
}
