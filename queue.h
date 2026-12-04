#ifndef QUEUE_H
#define QUEUE_H

typedef struct {
    int previous;
    int next;
} QueueLink;

/* Callers hold interrupts disabled and insert only unlinked slots. */
void queue_init(QueueLink* links, int head, int tail);
void queue_insert_before(QueueLink* links, int slot, int successor);
void queue_remove(QueueLink* links, int slot);

#endif
