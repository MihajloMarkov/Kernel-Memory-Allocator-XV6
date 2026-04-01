//
// Created by os on 2/5/26.
//

#ifndef XV6_RISCV_RISCV_BUDDY_H

#include "types.h"

#define MAX_ORDER 16
#define BLOCK_SIZE 4096

typedef int kernel_size_t;

void buddy_init(void *space, int block_num);
void *buddy_alloc(int order);
void buddy_free(void *addr, int order);

#define XV6_RISCV_RISCV_BUDDY_H

#endif //XV6_RISCV_RISCV_BUDDY_H