- **Breaking (source):** `event_dispatcher`, `fsm`, `coro::stepper` and `coro::protothread` are neither copyable nor movable (#319). Something else holds each one's address, or each one holds delegates bound to its owner:
  - a copied `event_dispatcher` kept the listeners the source later unsubscribed, and its ids named unrelated listeners on the other copy;
  - a copied or moved `fsm` kept calling hooks bound to the original owner;
  - a moved task left the scheduler pointing at the old object (heap-use-after-free) and resumed twice from the same point.

  Code that copies or moves one, or a class holding one, no longer compiles; nothing changes silently. To migrate, construct the object where it is used (static storage, or a member of an object that does not move), and pass it by reference.
