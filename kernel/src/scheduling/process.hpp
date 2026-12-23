#pragma once
#include "../interrupts/idt.hpp"
#include <cstddef>
#include "spinlock.h"
#include "../file_system/vsfs_layout.hpp"
#include "../file_system/file.hpp"

#define STARVING_TIME       1000
#define MAX_NAME_LEN        32
#define MAX_FILE_FD         1024
#define STACK_SIZE          (FRAME_SIZE * 4)
// highest address in thread's own half of the page table
#define USER_STACK_TOP      0x00007FFFFFFFF000ULL
#define STACK_GUARD_SIZE    FRAME_SIZE
#define HEAP_BASE           0x0000500000000000ULL

// limits for the argv a new process can be started with
#define MAX_ARGC            32
// total size of every argv string, NUL terminators included
#define MAX_ARG_BYTES       4096

// argv as the kernel holds it between the spawn syscall and the child's first instruction.
// strings are packed back to back in argv order, each one NUL terminated
struct spawn_args {
    int argc;
    // size of all strings in bytes
    size_t strings_size;
    char strings[MAX_ARG_BYTES];
};

typedef enum {
    READY,
    RUNNING,
    WAITING,
    SLEEPING,
    DEAD
} status_t;

class FileSystem;
struct process;

struct thread {
    struct interrupt_frame int_frame;
    size_t tid;
    volatile status_t status;
    char name[MAX_NAME_LEN];
    // pointer to next thread inside scheduler queue
    struct thread *next;
    // pointer to next thread that belongs to this thread's process
    struct thread *next_in_process;
    // pointer to previous thread
    struct thread *prev_in_process;
    // process that this thread belongs to
    struct process *parent;
    // last exact date the thread became ready
    // used to check if a thread is starving
    uint64_t ready_time;
    uint64_t wake_time;
    int base_level;
    int current_level;
    // nr of timer interrupts left to do its work (quantum)
    int ttl;
    void *stack_base;
    // stack used whenever userland threads goes into ring 0
    // heap-allocated (kernel/HHDM shared region), not part of the
    // process's own address space
    // kernelspace or userland
    void *kernel_stack;

    bool is_starving(uint64_t interrupt_nr) {
        if (status != READY)
            return false;
        return interrupt_nr - ready_time >= STARVING_TIME;
    }

    void thread_sleep(uint64_t ticks);
    void thread_exit();
    // you MUST put the tread into waiting yourself before calling this function.
    // failling to do so will make this function not do ANYTHING
    void wait_until_taken_out_of_waiting();
    void take_thread_out_of_waiting();
};

struct process {
    // process that spawned this process
    struct process *parent;
    // first child in list of this process' children
    struct process *child_list_head;
    // next child in this process' parent's children list
    struct process *next;
    struct file *fds[MAX_FILE_FD];
    struct inode *cwd;
    FileSystem *fs;
    uint64_t phys_page_table;
    struct thread* threads;
    // current end of the process' heap. not keeping this alligned to FRAME_SIZE
    // will lead to undefined behaviour
    uint64_t heap_end;
    size_t pid;
    size_t nr_of_threads;
    uint64_t next_stack_slot;
    char name[MAX_NAME_LEN];
    struct spinlock lock;
    bool is_kernel_process;
    // return value that will be reaped upon process finishing
    int return_value;
};

inline void thread::thread_exit() {
    acquire(&parent->lock);
    if (prev_in_process != nullptr)
        prev_in_process->next_in_process = next_in_process;
    else
        parent->threads = next_in_process;

    if (next_in_process != nullptr)
        next_in_process->prev_in_process = prev_in_process;
    parent->nr_of_threads--;

    release(&parent->lock);
    status = DEAD;
    while (true)
        asm volatile("hlt");
}

// note: no reason to ever create a new kernel process
// since all kernels programs will share the same address space

// used by kernel. exposing this function to userspace will lead to creashes
// creates a thread and notifies the scheduler about it
struct thread* add_kernel_thread(char* name, void(*function)(void*), void* arg,
                                    unsigned int base_level);
  
// creates a user process with 1 thread. notifies the scheduler about the thread
struct process *create_user_process(char *name, struct elf_source *src,
                    struct spawn_args *args);

// creates a thread for a userpsace process and notifies the scheduler about it
struct thread* add_user_thread(char* name, uint64_t entry_point, void* arg);

// maps a process struct to the current running program
// will only be used by the kernel to make itself known to the scheduler
struct process *make_current_execution_process(char* name);

// populates struct with basic information that will be used
// for building the process' heap and the scheduler
void populate_kernel_process_struct(struct process *proc);

// returns -1 if fd table if full
int find_first_free_fd(struct process *proc);
