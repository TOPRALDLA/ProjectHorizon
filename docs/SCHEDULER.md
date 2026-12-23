# Scheduling

## Current state

The kernel halts after printing its identification. No scheduler, threads,
timer interrupts, or context switching are implemented.

## Planned work

After exception handling and timer support are in place, introduce kernel
threads and an idle thread. Start with a single-CPU runnable queue and
timer-driven preemption. Define thread states and the context saved across a
switch before adding priorities or multiple CPUs.

Tests should verify that runnable threads make progress, blocked threads stay
off the runnable queue, and the idle thread runs when the queue is empty.
