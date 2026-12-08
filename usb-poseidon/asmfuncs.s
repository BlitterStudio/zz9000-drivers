#------------------------------------------------------------------------------
# Assembler frame for the C interrupt server. Exec's server chain tests the Z
# flag when a server returns: Z set calls the next server, Z clear ends the
# chain. C cannot promise a flag state at return, so the frame sets the flags
# from the C result. A nonzero result claims the interrupt.
#------------------------------------------------------------------------------
    .globl  _usb_event_isr
_usb_event_isr:
    jbsr    _cusb_event_isr
    tst.l   d0          /* Exec branches on Z and ignores D0 */
    rts
