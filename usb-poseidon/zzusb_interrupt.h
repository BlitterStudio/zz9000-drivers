/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZUSB_INTERRUPT_H
#define ZZUSB_INTERRUPT_H

#include <stdint.h>

#define ZZUSB_EVENT_INTERRUPT_BIT (1U << 4)
#define ZZUSB_EVENT_ACK_VALUE     ((1U << 3) | (1U << 8))
/* A primary request that set ZZUSB_FLAG_DONE_IRQ has completed. */
#define ZZUSB_DONE_INTERRUPT_BIT  (1U << 5)
#define ZZUSB_DONE_ACK_VALUE      ((1U << 3) | (1U << 9))

static inline int zzusb_event_interrupt_pending(uint16_t status)
{
    return (status & ZZUSB_EVENT_INTERRUPT_BIT) != 0;
}

static inline int zzusb_done_interrupt_pending(uint16_t status)
{
    return (status & ZZUSB_DONE_INTERRUPT_BIT) != 0;
}

/*
 * The value the interrupt server writes to acknowledge the USB sources that
 * the status word shows, both in one write; 0 when neither is pending and
 * the interrupt belongs to another server.
 */
static inline uint16_t zzusb_isr_ack_value(uint16_t status)
{
    uint16_t ack = 0;

    if (zzusb_event_interrupt_pending(status))
        ack |= ZZUSB_EVENT_ACK_VALUE;
    if (zzusb_done_interrupt_pending(status))
        ack |= ZZUSB_DONE_ACK_VALUE;
    return ack;
}

/*
 * The worker's timer expired without an event interrupt. Firmware with the
 * event capability keeps the event bit set until it is acknowledged, so one
 * status read tells whether a completion is waiting, including one whose
 * interrupt never reached the server. Asking every armed endpoint instead
 * costs a mailbox round trip per endpoint per tick, which they answer with
 * NAK. Without the capability there is no bit and the endpoints are asked.
 */
static inline int zzusb_timer_reap_due(int event_capable, uint16_t status)
{
    return !event_capable || zzusb_event_interrupt_pending(status);
}

/*
 * How often the worker's timer runs for armed interrupt endpoints. While
 * event interrupts arrive the timer has nothing to find, so it runs at the
 * caller's slow period. A status read that finds the bit set means an
 * interrupt did not arrive: the timer then follows the endpoint interval
 * until this many reads in a row found nothing. Firmware without the event
 * capability always gets the endpoint interval, and so does a unit with an
 * endpoint that is not settled (zzusb_interrupt_slot_settled).
 */
#define ZZUSB_EVENT_FALLBACK_FAST_READS 200U

struct zzusb_event_fallback {
    uint16_t fast_reads;
};

static inline void zzusb_event_fallback_note(
    struct zzusb_event_fallback *fallback, int pending)
{
    if (pending)
        fallback->fast_reads = ZZUSB_EVENT_FALLBACK_FAST_READS;
    else if (fallback->fast_reads)
        fallback->fast_reads--;
}

/*
 * An endpoint is settled when it is armed with a request waiting and the
 * worker has nothing left to do for it: only a firmware event can change
 * that. An arm, stop or abort that is still outstanding, and the reuse
 * grace after a completion (no request), advance on the worker's timer.
 */
static inline int zzusb_interrupt_slot_settled(
    int has_request, int armed, int transition_pending)
{
    return has_request && armed && !transition_pending;
}

static inline uint32_t zzusb_event_fallback_period_us(
    const struct zzusb_event_fallback *fallback, int event_driven,
    uint32_t interval_us, uint32_t slow_us)
{
    if (event_driven && fallback->fast_reads == 0 && slow_us > interval_us)
        return slow_us;
    return interval_us;
}

enum zzusb_interrupt_action {
    ZZUSB_INTERRUPT_KEEP_PENDING = 0,
    ZZUSB_INTERRUPT_COMPLETE,
    ZZUSB_INTERRUPT_FAIL
};

static inline enum zzusb_interrupt_action zzusb_interrupt_classify(
    uint16_t status, uint32_t actual, int is_in, int zero_report)
{
    if (status == 0xfcU)
        return ZZUSB_INTERRUPT_KEEP_PENDING;
    if (status != 0x00U)
        return ZZUSB_INTERRUPT_FAIL;
    if (is_in && (actual == 0 || zero_report))
        return ZZUSB_INTERRUPT_KEEP_PENDING;
    return ZZUSB_INTERRUPT_COMPLETE;
}

static inline int zzusb_interrupt_rearm_on_replace(
    int armed, int is_in, int parameters_changed)
{
    return armed && (!is_in || parameters_changed);
}
static inline int zzusb_interrupt_retain_endpoint(int is_in)
{
    return is_in;
}

static inline int zzusb_interrupt_abort_after_retire(
    int armed, int arm_in_progress)
{
    return armed && !arm_in_progress;
}

static inline int zzusb_interrupt_abort_reply_ready(
    int abort_waiting, int armed)
{
    return abort_waiting && !armed;
}

static inline unsigned zzusb_interrupt_next_slot(unsigned current,
                                                  unsigned slot_count)
{
    return slot_count ? (current + 1U) % slot_count : 0U;
}

#endif
