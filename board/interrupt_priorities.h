/*
 * Interrupt priorities, lower numbers win.
 *
 * The radio and the hop timer share one priority on purpose: neither can
 * interrupt the other, so the link code needs no locking between them.
 */
#ifndef BOARD_INTERRUPT_PRIORITIES_H
#define BOARD_INTERRUPT_PRIORITIES_H

#define IRQ_PRIORITY_SERIAL 1U
#define IRQ_PRIORITY_TIME 2U
#define IRQ_PRIORITY_LINK 4U

#endif
