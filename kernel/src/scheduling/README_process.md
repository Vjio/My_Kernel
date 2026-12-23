## Processes

- all children process of the same process form a linked list
- upon process end (all threads have ended), a process becomes a zombie process. it has teared down its virtual address space, but still has a struct alocated to it
- a zomie process gets freed when its parent does wait(child_pid) and reads its return value
- (TODO) orphaned processes are adopted by the kernel process and will eventually be reaped by it

## Threads

- all threads that belong to the same process form a linked list
- upon exit, a thread's struct will be freed by the scheduler_queue it belongs to
