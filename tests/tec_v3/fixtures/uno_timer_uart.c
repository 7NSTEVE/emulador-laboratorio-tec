// Standalone Uno / ATmega328P fixture. No Arduino runtime or external libraries.
#include <avr/io.h>
#include <avr/interrupt.h>

#if F_CPU != 16000000UL
#error This fixture expects a 16 MHz Uno
#endif

ISR(TIMER0_OVF_vect) {
    PINB = _BV(PB5);  // Toggle the PB5 output latch (D13).
    UDR0 = (PORTB & _BV(PB5)) ? 'H' : 'L';
}

int main(void) {
    DDRB = _BV(DDB5);
    PORTB = 0;
    UBRR0 = 103;  // 9600 nominal, 8N1. A frame fits between overflows.
    UCSR0B = _BV(TXEN0);
    UCSR0C = _BV(UCSZ01) | _BV(UCSZ00);
    TCCR0A = 0;
    TCNT0 = 0;
    TIMSK0 = _BV(TOIE0);
    TCCR0B = _BV(CS02);  // Timer0 normal mode: divide the input clock by 256.
    sei();
    for (;;) {}
}
