// layout of the shared memory object, used by both the producer and the consumer
#ifndef SHARED_BOARD_H
#define SHARED_BOARD_H

#include <semaphore.h>
#include <sys/mman.h>   // munmap, shm_unlink

#define MAX_BUFFER_SLOTS 1000
#define SHM_NAME "/lab_shared_board"

typedef struct {
    char commodity_name[11];
    double commodity_price;
} BufferSlot;

typedef struct {
    sem_t mutex;
    sem_t empty;
    sem_t full;
    int N;
    int in;
    int out;
    int attached;   // number of processes using the board
    BufferSlot slots[MAX_BUFFER_SLOTS];
    volatile int ready;
} SharedBoard;

// call once after the board is ready
static inline void attach_board(SharedBoard *board)
{
    __sync_add_and_fetch(&board->attached, 1);
}

// call once before exiting, the last process to leave removes the object
static inline void detach_board(SharedBoard *board)
{
    int left = __sync_sub_and_fetch(&board->attached, 1);
    munmap(board, sizeof(SharedBoard));
    if (left == 0)
        shm_unlink(SHM_NAME);
}

#endif
