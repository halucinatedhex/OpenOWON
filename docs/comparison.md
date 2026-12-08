# OpenOWON compared with the stock firmware

Feature by feature, with screenshots. For how to use each one, see the
[user guide](features.md).

| Feature | Stock | OpenOWON | Details |
| --- | --- | --- | --- |
| **Autoranging** | slow | **fast** | • jumps straight to the right range instead of one at a time<br>• hunts with fast conversions, then measures at full resolution<br>• leads lifted: ~0.3 s (stock 7–9 s); touched: 0.3–0.8 s (stock ~3.5 s)<br>• DC 0 → 25 V: 0.4–0.6 s |
| **Reading rate** | 1–3 /s | **4–16 /s** | • SPEED low / mid / high: ~4 / 8 / 16 readings a second<br>• even low is faster than stock's fastest |
| **Display response** | ~4 s to settle | **instant** | • a big change shows within one conversion<br>• noise near a range boundary doesn't make the range flap |
| **Settings at power-on** | partly forgotten | **all kept** | • function, speed and every menu setting<br>• stored power-cut-safe: a cut mid-save keeps the old or the new value |
| **Data log** | 1,000 points | **10,668 points** | • survives power cuts<br>• fast mode: every 15 ms (DC V, DC I, ohms), like stock's internal recorder<br>• rolling (overwrite the oldest) or stop when full<br>• browse on screen with a cursor<br>• download with `LOG:DATA?`, or in stock's own format (`INT:RECord?`)<br><img src="screens/log-browse.png" width="240" alt="log-browse"> |
| **Trend graph** | ✗ | ✓ | • 51 s, 4 min or 26 min<br>• auto or full-scale axis, pause<br><img src="screens/graph.gif" width="240" alt="graph"> |
| **Histogram** | ✗ | ✓ | • the spread of readings, from the graph screen<br>• mean and standard deviation<br><img src="screens/histogram.png" width="240" alt="histogram"> |
| **Mini graph under the reading** | ✗ | ✓ | • the trend, or its histogram, drawn under the big digits<br>• the number stays big; the history is visible at the same time<br><img src="screens/mini-trend.png" width="240" alt="mini trend"> <img src="screens/mini-hist.png" width="240" alt="mini histogram"> |
| **Bar graph** | ✗ | ✓ | • under the reading, zero in the middle for DC and REL<br><img src="screens/bargraph.png" width="240" alt="bargraph"> |
| **Saved readings** | the 1,000-point log keeps each point's function, shown as a list | **169, mixed units, timed** | • F5 saves the reading on screen, in any function<br>• a list on the meter: number, time, value and unit<br>• survives power cuts<br>• download with `SAVE:DATA?` in stock's format |
| **Clock and timestamps** | ✗ | ✓ | • a real-time clock on its backup cell, set over SCPI<br>• each recording keeps its start time; the browse cursor shows clock time |
| **Statistics with REL** | ✗ | ✓ | • REL works alongside min / max / average and dB/dBm<br><img src="screens/stats.png" width="240" alt="stats"> |
| **Auto-hold** | ✗ | ✓ | • probe, wait for the beep, lift, read<br>• RUN/STOP cycles run → hold → auto-hold<br><img src="screens/autohold.png" width="240" alt="autohold"> |
| **Beeper** | one tone | **adjustable** | • pitch and volume<br>• the key click at its own volume, down to off, with continuity still loud<br>• seven styles: classic, soft, chirp, drop, double, two-tone, warble<br>• attack, release and glide<br><img src="screens/beeper.png" width="240" alt="beeper"> |
| **Diode beep** | fixed | **per junction** | • one short beep per junction<br>• at a threshold you choose<br><img src="screens/diode.png" width="240" alt="diode"> |
| **Backlight** | 31–100%, whines | **10–100%, silent** | • dims after a timeout you set<br>• PWM above hearing<br><img src="screens/utility.png" width="240" alt="utility"> |
| **Switching off** | after an idle time, in hours | **idle, empty battery, or from the menu** | • AUTO OFF: 5–60 min, never during a recording<br>• LOW BATT OFF: before the cell runs flat<br>• a 30 s notice first; any key keeps it on |
| **Steady digits** | the number shifts as digits change | **the decimal point stays put** | • equal-width digits in the stock font (Utility → Digits; STOCK keeps the old look) |
| **F5 shortcut** | F5 idle in volts, ohms, capacitance | **a key you choose** | • speed by default; or beeper, theme<br>• current, frequency, temperature and dBm keep their F5 |
| **Look** | one theme | **five themes** | • anti-aliased font with real units (mA, kΩ, µF)<br><img src="screens/theme-stock.png" width="118" alt="stock theme"> <img src="screens/theme-dark.png" width="118" alt="dark theme"> <img src="screens/theme-amber.png" width="118" alt="amber theme"> <img src="screens/theme-paper.png" width="118" alt="paper theme"> <img src="screens/theme-synthwave.png" width="118" alt="synthwave theme"> |
| **Temperature** | K, PT100 | **K, PT100, PT1000** | • PT100 lead-resistance correction<br>• cold-junction offset<br>• raw thermocouple mV beside the reading<br><img src="screens/thermocouple.png" width="240" alt="thermocouple"> |
| **AC band warning** | ✗ | ✓ | • flags AC readings above the range's flat band (dual display)<br>• dual display: AC volts or current with frequency, or the AC and DC parts of one input<br><img src="screens/dual.png" width="240" alt="dual"> |
| **Power and energy** | ✗ | ✓ | • DC current with volts on the same leads: watts, plus Wh, mAh and elapsed time<br>• for charging or discharging a battery: net totals, signed<br>• DUAL → POWER on DC current; above 5 mA use the A jack (a relay on the 50/500 mA ranges)<br>• `MEAS:POW?`, `MEAS:ENER?`<br><img src="screens/power.png" width="240" alt="power"> |
| **10 A input** | ✗ | ✓ | • alarm after 30 s above 7 A, then a rest countdown |
| **Live view** | ✗ | ✓ | • the meter in your browser from the installer app, over USB: a big reading, plots, statistics, histogram, every control |
| **Wi-Fi** | ✗ | **with an OpenOWON Link** | • an ESP32-C3 in place of the USB board: the same page on your network ([link.md](link.md))<br>• installs from the page too (not yet tried on a meter) |
| **Remote control** | quirky | **conventional SCPI** | • continuity / diode swap fixed<br>• stock's reply formats kept<br>• commands for the log, the beeper and calibration |
| **Calibration** | service menus can wipe it | **read-only** | • the factory calibration is read, never written<br>• an optional user calibration on top, in its own storage<br>• a calibration page: every slot's gain and zero, user corrections, implausible slots flagged |
| **Updates** | OWON's tool | **USB serial** | • through OWON's bootloader, which is kept<br>• no opening the case |
| **Source** | closed | **open** | • everything here is in this repository |


Stock behaviour was measured on our V4.3.0 meter or reported on the
[EEVblog XDM1041 thread](https://www.eevblog.com/forum/testgear/owon-xdm1041-the-unknown-multimeter/)
([summary](community-research.md)).
