# Scheduling

## Design

`sched.c` runs kernel threads round-robin on every CPU from one shared queue.
Each CPU's local APIC timer interrupts at 100 Hz and preempts the running
thread if another is ready. When a thread becomes ready, an idle CPU is woken
with an interprocessor interrupt. Each CPU halts in its idle thread otherwise.

A thread is ready, running, blocked on a channel, sleeping, or a zombie.
Zombies are freed by the next `thread_create`.

## Rules

- The scheduler lock is held across `context_switch` and released by the next
  thread, so a stack is never used by two CPUs.
- `sched_block` releases the caller's lock only after taking the scheduler
  lock, so a wakeup cannot be lost.
- A context switch saves the callee-saved registers. Preempted threads keep
  their full interrupt frame on their own stack.
- Do not block while holding a spinlock or inside an IRQ handler.

## Not implemented

Priorities, CPU affinity, per-CPU queues, and processes.
