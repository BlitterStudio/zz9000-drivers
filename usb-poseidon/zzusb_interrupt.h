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
 * The reply of PERIODIC_READY: the endpoints that have a completion queued,
 * oldest first. Big-endian u16 count, u16 reserved, then per entry u8 device
 * address, u8 endpoint address (number, 0x80 for IN), u16 device generation.
 */
#define ZZUSB_READY_HEADER_SIZE 4U
#define ZZUSB_READY_ENTRY_SIZE  4U
#define ZZUSB_READY_MAX_ENTRIES 16U
#define ZZUSB_READY_SIZE        (ZZUSB_READY_HEADER_SIZE + \
                                 ZZUSB_READY_MAX_ENTRIES * \
                                 ZZUSB_READY_ENTRY_SIZE)

struct zzusb_ready_set {
    uint16_t count;
    uint8_t address[ZZUSB_READY_MAX_ENTRIES];
    uint8_t endpoint[ZZUSB_READY_MAX_ENTRIES];
    uint16_t generation[ZZUSB_READY_MAX_ENTRIES];
};

/* Returns 0 for a reply that is short or names more entries than fit, and
 * the caller then reaps every armed endpoint as without the command. */
static inline int zzusb_ready_parse(const volatile uint8_t *payload,
                                    uint32_t length,
                                    struct zzusb_ready_set *set)
{
    uint16_t count;
    uint16_t entry;

    if (length < ZZUSB_READY_HEADER_SIZE)
        return 0;
    count = (uint16_t)((payload[0] << 8) | payload[1]);
    if (count > ZZUSB_READY_MAX_ENTRIES ||
        length < ZZUSB_READY_HEADER_SIZE + count * ZZUSB_READY_ENTRY_SIZE)
        return 0;
    for (entry = 0; entry < count; entry++) {
        const volatile uint8_t *p = payload + ZZUSB_READY_HEADER_SIZE +
                                    entry * ZZUSB_READY_ENTRY_SIZE;

        set->address[entry] = p[0];
        set->endpoint[entry] = p[1];
        set->generation[entry] = (uint16_t)((p[2] << 8) | p[3]);
    }
    set->count = count;
    return 1;
}

/* Whether the endpoint a PERIODIC_REAP would name has a completion queued. */
static inline int zzusb_ready_contains(const struct zzusb_ready_set *set,
                                       uint32_t address, uint16_t endpoint,
                                       uint16_t direction,
                                       uint16_t generation)
{
    uint8_t endpoint_address =
        (uint8_t)((endpoint & 0x0fU) | (direction & 0x80U));
    uint16_t entry;

    for (entry = 0; entry < set->count; entry++) {
        if (set->address[entry] == address &&
            set->endpoint[entry] == endpoint_address &&
            set->generation[entry] == generation)
            return 1;
    }
    return 0;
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
