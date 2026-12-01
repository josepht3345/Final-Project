# ESP32 Puzzle Box

Aaron Mendez and Joseph Torres · Team 4 · Microprocessor Systems II

This ESP-IDF project builds as a single ESP32 or as a controller and UART verifier. It started from Joseph's [November 28 source snapshot](https://github.com/josepht3345/Final-Project/tree/80917616d2c928b21bad628dfddb415334885f87). The [wiring schematic](docs/PuzzleBox_Wiring.pdf) shows the pin assignments, power rails, and 74LS245 orientation for the two-board build.

## Hardware test results

- The two-board system reached **Box unlocked** with the servo disconnected. The portal, UART verification, and LCD worked in the same run. The portal shows the result of verification and the servo command.
- The LCD blanked when its nominal 5 V rail measured around 3 V. Swapping batteries restored the supply to roughly 5 V and the display worked again. The battery voltage dropped significantly under load.
- In a subsequent run, the portal reached **Box unlocked** and the servo buzzed with little or no movement. Its supply was reported at roughly 2 V. Retest the servo with a regulated 5 V supply before checking the physical latch. Disconnect the linkage, verify the voltage at the servo while it moves, and keep the LCD and servo positive rails separate with a shared ground.

## Parts and connections

Use a classic ESP32-WROOM DevKit. Add a second identical board for the UART configuration. The default display is the bare QAPASS 1602A 16×2 LCD in write-only 4-bit mode. The PCF8574 I²C backpack remains selectable as a second interface.

| Part | Controller connection |
| --- | --- |
| Three 10 kΩ linear pots | Wipers to GPIO33, 32, and 35, which control LEDs 3, 2, and 1. Outer legs to 3V3 and GND |
| Reference LED and LEDs 1–3 | GPIO18, 26, 19, and 4 respectively. Each uses a 330 Ω series resistor and returns to GND |
| Hidden button | Normally open momentary switch between GPIO5 and GND |
| Joystick | 3V3, GND, VRx to GPIO34, VRy to VN/SVN (GPIO39), SW to GPIO23 |
| Light sensor | 3V3 through LDR to VP/SVP (GPIO36). 10 kΩ and 100 nF each from that node to GND |
| Servo | Signal to GPIO15. External 5 V supply sized for the chosen servo and common ground. Confirm 3.3 V signal compatibility for the chosen servo |
| Active piezo buzzer | GPIO27 through 1 kΩ to a 2N2222A base. Use a 100 kΩ base pull-down. Connect the buzzer between external 5 V and the collector. Emitter to GND |

### QAPASS 1602A parallel display

The wiring PDF shows the two-board build. Connect the LCD to ESP32 2 (the verifier) using sheet 4. For standalone firmware, use the alternate single-board pin mapping in the table below. Sheet 4 shows the DIP-20 74LS245 as a bench-test option with a 1 kΩ pull-down from U3 pin 3 to ground. An SN74AHCT245N uses the same pin assignments with a 10 kΩ pull-down and provides a higher output-high voltage for LCD modules that need it.

| LCD pin | Label | Connection for ESP32 2 (verifier) |
| --- | --- | --- |
| 1 | VSS | Common GND |
| 2 | **VDD** | **MB V2 +5 V directly (LCD logic power)** |
| 3 | V0 | Middle leg of the 10 kΩ contrast pot |
| 4 | RS | U3 pin 18, with U3 pin 2 fed by ESP32 2 D21 |
| 5 | RW | Common GND for write-only mode |
| 6 | E | U3 pin 17, with U3 pin 3 fed by ESP32 2 D22 |
| 7 | D0 | Leave open |
| 8 | D1 | Leave open |
| 9 | D2 | Leave open |
| 10 | D3 | Leave open |
| 11 | D4 | U3 pin 16, with U3 pin 4 fed by ESP32 2 D14 |
| 12 | D5 | U3 pin 15, with U3 pin 5 fed by ESP32 2 D25 |
| 13 | D6 | U3 pin 14, with U3 pin 6 fed by ESP32 2 D26 |
| 14 | D7 | U3 pin 13, with U3 pin 7 fed by ESP32 2 D19 |
| 15 | A | MB V2 +5 V through 220 Ω (backlight positive) |
| 16 | K | Common GND (backlight negative) |

For standalone firmware, use the same signal mapping except that GPIO16 feeds U3 pin 6 and GPIO17 feeds U3 pin 7. Wire the contrast pot's outer legs to MB V2 +5 V and common GND.

With the 74LS245 notch pointing up, pin 1 is at the top left and pin 20 is at the top right. Connect U3 pins 1 (DIR) and 20 (VCC) to MB V2 +5 V. Connect U3 pins 8, 9, 10 (GND), and 19 (/OE) to common GND. Leave U3 pins 11 and 12 open. Place 100 nF across U3 pins 20 and 10.

For the one-cable LCD test, connect ESP32 2 GND to the MB V2 ground rail and leave ESP32 2 VIN open while using USB power. Check for about 5 V between LCD pins 2 and 1 if you have a meter. Power the display rail before restarting ESP32 2, then adjust the contrast pot. The backlight has its own power pins and can light even if LCD pin 2 is disconnected.

### Other display and UART options

Select the I²C option in menuconfig if using a PCF8574 backpack. Wire its SDA to GPIO21 and SCL to GPIO22 through a bidirectional I²C level shifter. The default backpack address is `0x27`.

Use UART2 at 115200 baud, 8N1. On the pictured DevKit, RX2 and TX2 are between D4 and D5. TX0 and RX0 are used for USB flashing and logs.

| ESP32 1 controller | ESP32 2 verifier |
| --- | --- |
| TX2 (GPIO17) | RX2 (GPIO16) |
| RX2 (GPIO16) | TX2 (GPIO17) |
| GND | Common GND |

Keep external 5 V off the DevKit's 5 V pin while that board is powered via USB. If the ELEGOO MB V2 supplies the LCD rail, check its 5 V setting and keep the loaded servo on a separate adequate 5 V source.

## Build and flash

ESP-IDF 6.1 was used to build all three profiles. Run the commands from the directory containing this README after activating ESP-IDF. This project uses only bundled IDF components. `IDF_COMPONENT_MANAGER=0` is optional on a normal installation and was needed in the restricted build environment.

**Standalone** is the default when starting with a fresh `sdkconfig`.

```sh
idf.py build
idf.py -p YOUR_CONTROLLER_SERIAL_PORT flash monitor
```

**Two-board build.** Use a separate build directory and sdkconfig per role, including when flashing.

```sh
idf.py -B build-controller -D SDKCONFIG=sdkconfig.controller \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.controller' build
idf.py -B build-verifier -D SDKCONFIG=sdkconfig.verifier \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.verifier' build
idf.py -B build-controller -D SDKCONFIG=sdkconfig.controller \
  -p YOUR_CONTROLLER_SERIAL_PORT flash
idf.py -B build-verifier -D SDKCONFIG=sdkconfig.verifier \
  -p YOUR_VERIFIER_SERIAL_PORT flash
```

Use the same build directory and sdkconfig options with `menuconfig` to invert a joystick axis, choose an LCD interface, or change the optional I²C address. For an ESP32-WROVER board, choose free UART pins and update the schematic and the `uart_set_pin` call before wiring the two-board option.

## One-cable bench tests

Keep the inter-board TX2 and RX2 wires disconnected during the separate tests. Use USB to power and flash one ESP32 at a time, leaving that ESP32's VIN unconnected. Keep the servo linkage detached for the controller test.

The bench builds use their own configuration files so production controller and verifier builds retain their normal UART behavior. Build each with the extra `sdkconfig.defaults.bench` overlay.

```sh
idf.py -B build-bench-verifier -D SDKCONFIG=sdkconfig.bench-verifier \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.verifier;sdkconfig.defaults.bench' build
idf.py -B build-bench-controller -D SDKCONFIG=sdkconfig.bench-controller \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.controller;sdkconfig.defaults.bench' build
```

To flash one, use its same build directory and SDKCONFIG with `-p YOUR_SERIAL_PORT flash monitor`, as in the production commands above.

- **ESP32 2** checks valid RSA, an incorrect key, an incorrect answer, a malformed packet and a display command on boot. Look for five PASS lines and **PUZZLE BOX / C = 1992** on the LCD. If desired, jumper **its own TX2 to its own RX2** with power off and reset to test its UART pins. Remove that jumper before reconnecting the other ESP32.
- **ESP32 1** exercises the actual Wi-Fi portal, switches, LEDs, light sensor, joystick, buzzer, and servo command while verifying RSA locally. Try a wrong answer first and then the correct one. The serial monitor identifies this as the controller bench image.
- **Final two-board test** uses the production controller and verifier images. Flash each with the same USB cable, power both boards for the test, and restore the crossed UART wires with power off. The separate tests cannot establish the end-to-end UART link.

## Bring-up and demonstration

Center the joystick and leave the photoresistor at ambient light when resetting the controller. The game starts at power-on with D13 unused. Start the first servo check with the latch linkage disconnected. The firmware starts at 1,500 µs locked and commands 600 µs to open. Confirm both endpoints before attaching the linkage. Power the verifier before starting a dual-board playthrough.

1. Connect a phone or laptop to the **Puzzle Box** Wi-Fi network. Open [http://192.168.4.1](http://192.168.4.1). The portal uses the controller's eight-minute clock.
2. Turn the three pots until their LEDs blink in phase with the reference and press the hidden button. A premature press sounds the buzzer and changes the target interval.
3. Shine a light onto the sensor and hold it for about half a second. The boot log prints the baseline and trigger ADC counts. If the target is above 4095, shade the sensor and reset.
4. Tilt and click **Up → Right → Left**, one click per direction using the joystick's built-in switch. A neutral or diagonal click is ignored. An incorrect cardinal direction resets the sequence and sounds the buzzer. Set axis inversion under **Puzzle Box** in menuconfig if directions are reversed.
5. Count the flashes of LED 1, then LED 2, then LED 3. Enter the counts in the portal. Press the hidden button to replay if needed.
6. Follow the three steps in the portal. Open the key hint if needed, enter the private exponent **2753**, and use the decrypt button to calculate **32**. Enter that number and submit. The LCD and portal show **1992**, generated as `32^17 mod 3233`.
7. Test a wrong code, wrong key, and wrong answer before the successful run. To check a verifier outage in two-board mode, power both boards off, disconnect both UART signal wires, and start the controller again. The portal should report a link error and the latch should stay locked. Timer expiry should also keep the latch locked.

Capture an assembled-box photo, a portal screenshot on the RSA stage, and a photo or video of the latch opening. Record observed results and adjust the report before submitting.

## Firmware map

| File | Responsibility |
| --- | --- |
| `main/main.c` | Stage transitions, ISR notifications, FreeRTOS tasks, and final unlock semaphore |
| `main/puzzle_io.c` | GPIO, ADC1, servo PWM, buzzer, and LCD |
| `main/puzzle_web.c` and `main/index.html` | SoftAP, HTTP endpoints, countdown, and touch keypad |
| `main/puzzle_logic.c` | LED timing, joystick validation, decimal parsing, and modular exponentiation |
| `main/puzzle_link.c` | Standalone RSA verification or two-board verification over UART |
