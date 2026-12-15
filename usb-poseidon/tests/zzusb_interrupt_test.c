#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "../zzusb_interrupt.h"

int main(void)
{
    unsigned replies = 0;
    unsigned reads;
    enum zzusb_interrupt_action action;
    struct zzusb_event_fallback fallback = { 0 };

    assert(!zzusb_event_interrupt_pending(0));
    assert(!zzusb_event_interrupt_pending(1U | 2U | 4U));
    assert(zzusb_event_interrupt_pending(ZZUSB_EVENT_INTERRUPT_BIT));
    assert(ZZUSB_EVENT_ACK_VALUE == ((1U << 3) | (1U << 8)));

    /* The server acknowledges exactly the USB sources it saw, in one
     * write, and leaves the other card sources to their servers. */
    assert(zzusb_isr_ack_value(0) == 0);
    assert(zzusb_isr_ack_value(1U | 2U | 4U | 8U) == 0);
    assert(zzusb_isr_ack_value(ZZUSB_EVENT_INTERRUPT_BIT) ==
           ZZUSB_EVENT_ACK_VALUE);
    assert(zzusb_isr_ack_value(ZZUSB_DONE_INTERRUPT_BIT | 1U) ==
           ZZUSB_DONE_ACK_VALUE);
    assert(zzusb_isr_ack_value(ZZUSB_EVENT_INTERRUPT_BIT |
                               ZZUSB_DONE_INTERRUPT_BIT) ==
           ((1U << 3) | (1U << 8) | (1U << 9)));
    /* PERIODIC_READY: the reap pass asks only the endpoints listed. */
    {
        static const uint8_t reply[] = {
            0x00, 0x02, 0x00, 0x00,
            0x05, 0x81, 0x00, 0x07,    /* address 5, EP1 IN, generation 7 */
            0x05, 0x02, 0x01, 0x00     /* address 5, EP2 OUT, generation 256 */
        };
        static const uint8_t too_many[] = { 0x00, 0x11, 0x00, 0x00 };
        static const uint8_t empty[] = { 0x00, 0x00, 0x00, 0x00 };
        struct zzusb_ready_set set;

        assert(ZZUSB_READY_SIZE == 68U);
        assert(zzusb_ready_parse(reply, sizeof(reply), &set));
        assert(set.count == 2);
        assert(zzusb_ready_contains(&set, 5, 1, 0x80, 7));
        assert(zzusb_ready_contains(&set, 5, 2, 0x00, 256));
        /* Another direction, generation or address is not listed. */
        assert(!zzusb_ready_contains(&set, 5, 1, 0x00, 7));
        assert(!zzusb_ready_contains(&set, 5, 1, 0x80, 8));
        assert(!zzusb_ready_contains(&set, 6, 1, 0x80, 7));
        /* A reply cut short or naming more entries than exist is not used. */
        assert(!zzusb_ready_parse(reply, sizeof(reply) - 1, &set));
        assert(!zzusb_ready_parse(reply, 3, &set));
        assert(!zzusb_ready_parse(too_many, ZZUSB_READY_SIZE, &set));
        /* An empty list is a valid answer: nothing to reap. */
        assert(zzusb_ready_parse(empty, sizeof(empty), &set));
        assert(set.count == 0);
        assert(!zzusb_ready_contains(&set, 5, 1, 0x80, 7));
    }

    /* A completion is not a periodic event: the worker must not reap. */
    assert(!zzusb_event_interrupt_pending(ZZUSB_DONE_INTERRUPT_BIT));
    assert(!zzusb_timer_reap_due(1, ZZUSB_DONE_INTERRUPT_BIT));
    assert(!zzusb_timer_reap_due(1, 0));
    assert(!zzusb_timer_reap_due(1, 1U | 2U | 4U | 8U));
    assert(zzusb_timer_reap_due(1, ZZUSB_EVENT_INTERRUPT_BIT));
    assert(zzusb_timer_reap_due(0, 0));
    assert(zzusb_timer_reap_due(0, ZZUSB_EVENT_INTERRUPT_BIT));

    /* Interrupts arrive: the timer runs at the slow period. */
    assert(zzusb_event_fallback_period_us(&fallback, 1, 10000U, 100000U) ==
           100000U);
    zzusb_event_fallback_note(&fallback, 0);
    assert(zzusb_event_fallback_period_us(&fallback, 1, 10000U, 100000U) ==
           100000U);
    /* An endpoint slower than the slow period keeps its own interval. */
    assert(zzusb_event_fallback_period_us(&fallback, 1, 255000U, 100000U) ==
           255000U);
    /* Firmware without events, or an endpoint the worker still has to
     * act on, keeps the endpoint interval. */
    assert(zzusb_event_fallback_period_us(&fallback, 0, 10000U, 100000U) ==
           10000U);
    assert(zzusb_interrupt_slot_settled(1, 1, 0));
    assert(!zzusb_interrupt_slot_settled(0, 1, 0));
    assert(!zzusb_interrupt_slot_settled(1, 0, 0));
    assert(!zzusb_interrupt_slot_settled(1, 1, 1));
    /* A read that found a waiting completion: the endpoint interval, until
     * the configured number of reads in a row found nothing. */
    zzusb_event_fallback_note(&fallback, 1);
    for (reads = 0; reads < ZZUSB_EVENT_FALLBACK_FAST_READS; reads++) {
        assert(zzusb_event_fallback_period_us(&fallback, 1, 10000U,
                                              100000U) == 10000U);
        if (reads == 10U)
            zzusb_event_fallback_note(&fallback, 1);
        else
            zzusb_event_fallback_note(&fallback, 0);
    }
    /* The hit at read 10 restarted the count. */
    assert(zzusb_event_fallback_period_us(&fallback, 1, 10000U, 100000U) ==
           10000U);
    for (reads = 0; reads < 11U; reads++)
        zzusb_event_fallback_note(&fallback, 0);
    assert(zzusb_event_fallback_period_us(&fallback, 1, 10000U, 100000U) ==
           100000U);

    assert(!zzusb_interrupt_rearm_on_replace(0, 0, 1));
    assert(!zzusb_interrupt_rearm_on_replace(1, 1, 0));
    assert(zzusb_interrupt_rearm_on_replace(1, 1, 1));
    assert(zzusb_interrupt_rearm_on_replace(1, 0, 0));
    assert(zzusb_interrupt_retain_endpoint(1));
    assert(!zzusb_interrupt_retain_endpoint(0));
    assert(zzusb_interrupt_next_slot(0, 4) == 1);
    assert(zzusb_interrupt_next_slot(3, 4) == 0);
    assert(zzusb_interrupt_next_slot(0, 0) == 0);

    assert(zzusb_interrupt_abort_after_retire(1, 0));
    assert(!zzusb_interrupt_abort_after_retire(1, 1));
    assert(!zzusb_interrupt_abort_after_retire(0, 0));
    assert(!zzusb_interrupt_abort_reply_ready(1, 1));
    assert(zzusb_interrupt_abort_reply_ready(1, 0));
    assert(!zzusb_interrupt_abort_reply_ready(0, 0));

    action = zzusb_interrupt_classify(0xfcU, 0, 1, 0);
    assert(action == ZZUSB_INTERRUPT_KEEP_PENDING);
    action = zzusb_interrupt_classify(0x00U, 0, 1, 0);
    assert(action == ZZUSB_INTERRUPT_KEEP_PENDING);
    action = zzusb_interrupt_classify(0x00U, 2, 1, 1);
    assert(action == ZZUSB_INTERRUPT_KEEP_PENDING);

    action = zzusb_interrupt_classify(0x00U, 8, 1, 0);
    if (action == ZZUSB_INTERRUPT_COMPLETE)
        replies++;
    assert(replies == 1);

    action = zzusb_interrupt_classify(0xfdU, 0, 1, 0);
    if (action == ZZUSB_INTERRUPT_FAIL)
        replies++;
    assert(replies == 2);

    puts("USB interrupt event, no-data, and exact completion contract satisfied");
    return 0;
}
