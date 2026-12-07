# Local changes to dsp56300

`dsp56300-dl4.patch` applies to dsp56300 at commit 5694221 (GPLv3, https://github.com/dsp56300/dsp56300).
Apply with `git -C third_party/dsp56300 apply ../../sim/patches/dsp56300-dl4.patch`.

1. `SHI::setCallbackPoll` (shi.h/.cpp): a host hook, called when the DSP reads HCSR while its receive FIFO is
   empty. The DL4 busy-waits for the next SPI word inside its SHI interrupt, a long interrupt during which the
   emulator runs no peripherals; the hook lets the host (the emulated 8051) clock the word in.
2. `SHI::exchange(word, raiseInterrupt = true)`: a word delivered while the DSP polls must not raise the receive
   interrupt again. The emulator queues it as an event and would serve it after the word has been taken.
3. `DmaChannel::setDCR` (dma.cpp): writing the same DCR again with DE set finishes the pending DE-triggered transfer
   and starts the next. The DL4 moves one delay-line word per DCR write inside its audio interrupt.

Anything distributed with these changes is GPLv3 and must ship this source.
