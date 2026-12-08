/* OpenOWON Link on an ESP32-C3 "Super Mini" (docs/link.md for the wiring).
 *
 * Pins avoid the strapping pins (2, 8, 9) and the C3's own USB (18, 19),
 * which carries the console and the first flash.
 */
#ifndef LINK_BOARD_H
#define LINK_BOARD_H

#ifndef LINK_FW_VERSION                 /* a build can name itself: -DLINK_FW_VERSION=\"link-0.2.0-rc6\" */
#define LINK_FW_VERSION     "link-0.2.1"
#endif

/* The meter's main board (GD32 USART0, PA9/PA10), 3.3 V. Not GPIO21: the
 * C3's boot ROM prints its banner on GPIO21 (U0TXD) at every reset, and
 * that must reach the PC, never the meter's serial input. */
#define PIN_METER_TX        7       /* -> GD32 RX (PA10) */
#define PIN_METER_RX        6       /* <- GD32 TX (PA9) */
#define METER_UART          UART_NUM_1

/* The meter's USB board (CH340): its RX/TX, level to be measured (divider if 5 V).
 * UART0 on its own pins, so the boot banner goes to the PC. */
/* The computer side is the C3's own USB serial port (it replaces the meter's
 * CH340 board). UART0 (GPIO21 TX, GPIO20 RX) carries the C3's log output:
 * unconnected in the meter, a USB-serial adapter reads it on the bench. */

/* Reset wire to CO5 RST (the GD32's NRST): open drain, pulled low to reset,
 * released (high impedance) otherwise. Never driven high. GPIO10 has no
 * strapping role and comes up as a floating input. */
#define PIN_METER_RESET     10

#define LINK_BAUD           115200
#define LINK_SCPI_PORT      5025    /* SCPI over TCP (raw socket): sigrok's tcp-raw, socat for RustyMeter */
/* Transmit power cap, in 0.25 dBm (esp_wifi_set_max_tx_power): 20 = 5 dBm.
 * The ESP32-C3 "Super Mini" has a poorly matched antenna, and at higher
 * power its transmissions don't get through. Measured with our board inside
 * the meter, signal from the router -40 dBm (bench, 2026-12-04): full power,
 * nothing connects; 8.5 dBm, the setup network works but joining a network
 * fails every time; 7 dBm, joins on the second attempt; 5 dBm, joins at the
 * first. Out of the case, 8.5 dBm was enough. Plenty for a meter in the same
 * room as the router; revisit if it lives further away.
 * This is the default: the level is a setting saved on the C3 (POST
 * /api/txpower), and /api/txtrial tries another (scripts/link-txsweep.py). */
#define LINK_WIFI_MAX_TX_QDBM  20

#define BACKLOG_ITEMS       6000    /* at most: ~6 min at 16 readings/s, 96 KB */
#define BACKLOG_RESERVE     (48 * 1024)   /* heap kept free after the backlog: sockets, frames */

#endif
