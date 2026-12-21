# What worked on the bench

The test used a Sonoff CC2652 coordinator with Home Assistant ZHA on Zigbee channel 20. Each S3 joined with its own identity. We left the first board running while bringing up the second.

## How we checked the join

1. **MAC association.** Each board received a successful association response and a distinct short address.
2. **Key transport and announcement.** The board authenticated the trust center message using mbedTLS, accepted the network key in RAM and sent a protected device announcement.
3. **Interview.** ZHA recorded `INTERVIEW_COMPLETE`, `CONFIGURED` and `INITIALIZED` for the original interviews. The coordinator's device count rose by one for each board.
4. **Fresh traffic.** An uncached Basic attribute read returned each board's model string. After adding the light endpoints we rejoined the same Feather, requested a new interview and checked the two descriptors in ZHA.
5. **Control.** We used Home Assistant light services, read the attributes back through ZHA and compared them with firmware telemetry. No USB command sets a light.

## Feather results

| Home Assistant command | ZHA readback | Board telemetry |
| --- | --- | --- |
| Backlight off | OnOff = false | GPIO 45 low, pixel stayed on |
| Backlight on | OnOff = true | GPIO 45 high |
| RGB (0, 90, 255), brightness 80 | CurrentLevel 80, CurrentX 9043, CurrentY 5898 | xy (9043, 5898), RGB (0, 7, 80) |
| RGB (0, 255, 110), brightness 32 | CurrentLevel 32 | xy (10878, 40959), RGB (0, 32, 3) |

Home Assistant sends xy coordinates for the color endpoint. [The conversion](../src/lighting.h) transforms xy into linear RGB, clips negative channels and scales the largest channel to the selected level. Serial RGB values are the bytes sent to the pixel. We did not measure optical output.

A few actual serial lines, with network identifiers omitted, show the path through the firmware.

```text
association request ack=1
trust center transport authenticated
device announce macACK=1 refill=50837/92160
ZCL ep=1 cluster=0006 cmd=00 backlight=0 led=1 level=48 xy=39189,25099 rgb=48,5,0
ZCL ep=2 cluster=0300 cmd=07 backlight=1 led=1 level=32 xy=10878,40959 rgb=0,32,3
```

## Where timing matters

- [Discovery](../src/radio.h) uses short transmissions and a snapshot decoder. At 40 MS/s the transmitter generates a staggered half-sine waveform from the 32-chip sequence for each four-bit symbol. The [decoder](../src/phy.h) compares phase transitions at multiple sample offsets and checks the frame checksum.
- [Live reception](../src/live.h) alternates SRAM banks at 16 MS/s. Every 1,024 samples provide 64 microseconds of work time, or 15,360 cycles at 240 MHz. The other CPU prepares the ACK waveform as soon as it knows the sequence byte. Transmission is gated on the checksum and destination. The target turnaround is 192 microseconds. Actual RF timing has not been measured with a scope.
- [Longer transmissions](../src/uplink.h) cycle through three banks, refilling 24 symbols at a time. Each full bank spans 384 microseconds, or 92,160 CPU cycles. The announcement above reported 50,837 cycles for its slowest measured refill.
- [Commissioning](../src/commission.h), [protected traffic](../src/endpoint.h) and [device discovery and commands](../src/interview.h) all run on the MCU. The Feather keeps its framebuffer in PSRAM.

## Limits observed

One early Feather run decoded matching ACKs for 29 of 104 polls. In the lighting run it decoded 92 of 120 at one checkpoint. The first S3 showed 436 of 586 in a separate run. These snapshots came from different sessions and conditions. They cannot establish a performance difference between boards or firmware versions. A missing ACK can mean the receiver missed the reply even when the coordinator heard the transmission.

We saw failed reads between successful ones and occasional long waits for color readback. The receiver has gaps between windows and while transmitting. Keep the coordinator close, allow time for an interview and verify the final state. This is unsuitable for critical control.

The experiment uses the standard shared commissioning credential and accepts a narrow set of coordinator frame formats. It has no durable rejoin, key rotation, mesh routing or full Zigbee compliance testing. NVS under `tt-zha` reserves outgoing frame counters in blocks. The network key is volatile. Preserve NVS across updates. Never publish a flash dump or private network configuration.
