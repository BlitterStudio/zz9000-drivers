#------------------------------------------------------------------------------
# Assembler frame for the C interrupt server. Exec's server chain tests the Z
# flag when a server returns: Z set calls the next server, Z clear ends the
# chain. C cannot promise a flag state at return, so the frame sets the flags
# from the C result. A nonzero result claims the interrupt.
#------------------------------------------------------------------------------
    .globl  _dev_isr
_dev_isr:
    jbsr    _cdev_isr
    tst.l   d0          /* Exec branches on Z and ignores D0 */
    rts
