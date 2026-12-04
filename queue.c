/* Topic 3, List & Queue, pp. 22, 28–29, 38: sentinel links and splicing.
 * Use table slots as indices because public PIDs can grow past the table size.
 */
#include "queue.h"

void queue_init(QueueLink* links, int head, int tail) {
    links[head].previous = -1;
    links[head].next = tail;
    links[tail].previous = head;
    links[tail].next = -1;
}

void queue_insert_before(QueueLink* links, int slot, int successor) {
    int predecessor = links[successor].previous;
    links[slot].previous = predecessor;
    links[slot].next = successor;
    links[predecessor].next = slot;
    links[successor].previous = slot;
}

void queue_remove(QueueLink* links, int slot) {
    int predecessor = links[slot].previous;
    int successor = links[slot].next;
    links[predecessor].next = successor;
    links[successor].previous = predecessor;
    links[slot].previous = -1;
    links[slot].next = -1;
}
