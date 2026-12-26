# The Air Is a Bus

Wi-Fi for people who already know what a bus is.

If you write kernel code, you know buses.  PCIe has lanes and a root
complex.  USB has a host that speaks first and devices that answer.  I2C
has a clock line and a pull-up.  Every one of them has wires, and every
one of them has someone in charge.

Wi-Fi is a bus too.  It has no wires and nobody is in charge.  Everyone
in range is on it, including your neighbor, the access point across the
street, the Bluetooth headset on your desk, and the microwave oven in the
kitchen.  They all share the same medium, they cannot hear while they
talk, and none of them signed an agreement.

Everything else in this document follows from that.

kwx is a family of drivers built on one framework: Broadcom SoftMAC and
FullMAC parts, MediaTek, Realtek, on PCIe, USB and SDIO.  The examples
below come from across the family.  A driver lands in this repository
once it has passed on hardware and every fix it needs in the operating
system is upstream.  No driver here patches or replaces any part of the
operating system; it runs on the stock kernel.

## The Medium

The bus has three neighborhoods.

**2.4 GHz** runs from 2.400 to 2.4835 GHz.  Channels are numbered 1 to 13,
spaced 5 MHz apart, but each one is 20 MHz wide.  Do the arithmetic and
only three of them stay out of each other's way: 1, 6 and 11.  This band
goes through walls, travels far, and is crowded with everything that was
ever cheap to build.  Bluetooth lives here.  So does the microwave oven.

**5 GHz** has more room.  Channels 36 to 165, 20 MHz each, and they do not
overlap.  It does not travel as far.  Part of the band is shared with
weather and military radar, so on those channels (52 to 144) a station
must listen before it may speak.  That rule is called DFS, and it is why
a kwx driver scans 5 GHz passively unless it is told otherwise.

**6 GHz** is the newest neighborhood.  No kwx driver uses it yet.

Wider channels are made by gluing 20 MHz channels together: 40, 80, 160
MHz.  Wider is faster.  It is also more neighbors to argue with.

## Taking Turns

A wire bus has an arbiter.  The air does not, so every station runs the
same polite algorithm and hopes the others do too.  It is called CSMA/CA,
and it works like a dinner table:

1. Listen.  If someone is talking, wait.
2. When the room goes quiet, wait a little longer.
3. Pick a random number and count down.  If someone starts talking, stop
   counting and go back to 1.
4. At zero, talk.
5. Wait for the listener to say "got it".  No answer means it did not
   arrive.  Double the random range and try again.

```mermaid
sequenceDiagram
    participant S as Station
    participant A as Access point
    Note over S: medium busy, wait
    Note over S: idle: DIFS + random backoff
    S->>A: data frame
    Note over A: SIFS (10 µs at 2.4 GHz, 16 µs at 5 GHz)
    A->>S: ACK
```

Step 5 is the part that surprises people.  Every unicast frame is
acknowledged, and the acknowledgment must start within 10 or 16
microseconds.  No operating system answers an interrupt in 10
microseconds.  So the acknowledgment is never sent by the driver.  It is
sent by the hardware, or by a small processor on the chip running
microcode.  Remember this.  It decides what a driver is allowed to do.

Every frame also carries a duration field, which says how long the
exchange will hold the air.  Stations that hear it set a timer and stay
quiet.  This is the closest thing the air has to a bus lock, and it is
honored on trust.

## The Frame

An 802.11 frame looks like Ethernet that went through customs.

| Field | Bytes | Purpose |
|---|---|---|
| Frame control | 2 | Type, subtype, direction, retry, power save |
| Duration | 2 | How long to keep everyone else quiet |
| Address 1 | 6 | Receiver |
| Address 2 | 6 | Transmitter |
| Address 3 | 6 | The network (BSSID), or the final destination |
| Sequence | 2 | Duplicate detection and reordering |
| Body | 0 to 2304+ | Payload |
| FCS | 4 | CRC32 |

Three addresses, sometimes four, because the transmitter and the
receiver on the air are not always the source and destination of the
data.  Your laptop sends to the access point, which forwards to the
router.  Ethernet never had to say that out loud.

In front of all of it the radio adds a preamble and a PHY header, which
say how fast the rest of the frame is encoded.  A SoftMAC driver receives
that header with every frame and strips it before net80211 sees
anything.

There are three kinds of frame:

- **Management**: beacons, probes, authentication, association.  The
  paperwork.
- **Control**: ACK, RTS, CTS, Block ACK.  The traffic lights.
- **Data**: what you actually wanted.

## Joining a Network

Your laptop does not connect to Wi-Fi.  It applies for membership.

```mermaid
sequenceDiagram
    participant S as Station
    participant A as Access point
    A-->>S: beacon (every 102.4 ms)
    S->>A: probe request
    A->>S: probe response
    S->>A: authentication
    A->>S: authentication
    S->>A: association request
    A->>S: association response
    Note over S,A: WPA2 4-way handshake (EAPOL)
    S->>A: data, encrypted
```

**Scan.**  Access points shout their name about ten times a second in a
beacon.  A station either listens on each channel (passive) or asks
"anyone here?" (active).  Passive is slow and polite.  Active is fast and
not allowed on radar channels.

**Authenticate.**  Despite the name, this step proves nothing.  With
WPA2 it is a formality kept for compatibility with a security scheme
that was broken before most of you had a smartphone.

**Associate.**  The station asks to join and states what it supports:
rates, channel widths, streams.  The access point gives it an
association ID.  The station is now on the network, and still cannot
send anything useful.

**The 4-way handshake.**  Both sides already know the passphrase.  They
never send it.  Each derives the same 256-bit key from it with
PBKDF2-HMAC-SHA1, using the network name as the salt and 4096 rounds.
Then they exchange two random numbers in four EAPOL frames and each
computes a fresh session key from the pair.  A second key, for broadcast
traffic, is handed over encrypted.  From here every data frame is
encrypted with AES in CCM mode, which is what "CCMP" means.

On FreeBSD the work is split three ways.  `wpa_supplicant(8)` runs the
handshake in userland.  net80211 runs the state machine in the kernel.
The driver installs the keys, and either encrypts frames itself in
software or asks the chip to do it.  Most chips in the family can do
both; on the MT7925, `hw.mthm.hwcrypto=1` picks the chip.

## How Fast

Speed on Wi-Fi is a product of four things:

- **Modulation and coding.**  The MCS index.  At 20 MHz, one stream,
  MCS 7 is 65 Mb/s, or 72.2 with the short guard interval.
- **Width.**  40 MHz roughly doubles it.  80 MHz roughly doubles it
  again.
- **Streams.**  Several antennas send different data at the same time.
  Three streams at 40 MHz is 450 Mb/s.
- **Overhead.**  The part nobody prints on the box.

That last one is where the bus bites.  Every frame pays for the backoff,
the preamble, the gap and the ACK, whether it carries 1500 bytes or 40.
At 65 Mb/s the payload is a small part of the exchange.  TCP adds its own
ACKs, which travel the other way and pay the same toll.  A link that
sends one frame per turn on the air reaches a fraction of its PHY rate,
and no amount of driver tuning changes that.

The fix is aggregation.  An A-MPDU packs up to 64 frames behind one
preamble, and the receiver answers all of them with a single Block ACK
that holds a bitmap.  One toll, many cars.  It is the single largest step
from "works" to "fast", and it is the next thing the family gets.

## Who Runs the MAC

So who handles all of this?  The answer splits wireless drivers into two
families.

```mermaid
flowchart LR
    subgraph SoftMAC
        A1[net80211] --> B1[driver builds frames]
        B1 --> C1[microcode: timing, ACK, retry]
        C1 --> D1[radio]
    end
    subgraph FullMAC
        A2[network stack] --> B2[driver passes Ethernet frames]
        B2 --> C2[firmware: scan, join, keys, everything]
        C2 --> D2[radio]
    end
```

**SoftMAC.**  The host builds every 802.11 frame, runs the join, picks
the rates, and programs the radio.  The chip runs a small microcode
program that only does what the host cannot do in time: acknowledgments,
retries, backoff.  The host owns the decisions.  It also owns every
bug.

**FullMAC.**  The chip is a computer running a complete Wi-Fi stack, and
the driver is a client that sends it Ethernet frames and commands.  The
host owns almost nothing.  It also cannot fix almost anything.

kwx has both, and the space in between:

- **SoftMAC**: `bcht` for Broadcom D11 parts (BCM4331 today, BCM4360 on
  the way) and the Realtek RTL8188F.  The chip runs microcode, and
  everything above it is ours: channel tuning, calibration, rate
  control, frame building, the PHY.
- **FullMAC**: `bcfm` for Broadcom FullMAC parts such as the BCM43602
  and BCM4364 on PCIe, and the SDIO parts found on small boards.  The
  firmware runs the stack; the driver speaks its protocol.
- **In between**: `mthm` for the MediaTek MT7925.  net80211 still runs
  the join, but the firmware does the scanning and keeps per-station
  state, and the driver talks to it through MCU commands.  It is a
  device that is a computer, treated like one.

One framework underneath all three.  The chip object and its lifetime
do not care who runs the MAC.

## One Chip, Two Drivers

Here is the part this repository exists for.

A modern Wi-Fi card is usually a combo chip: Wi-Fi and Bluetooth on one
piece of silicon, or two dies wired together, one radio front end, often
one antenna.  Almost every member of the family is one.  The MT7925
shows up as two devices on two buses: Wi-Fi on PCIe (`14c3:7925`) and
Bluetooth on USB (`0e8d:8c37`).  Broadcom parts pair a Wi-Fi chip with a
Bluetooth chip on USB or UART.  The operating system sees two unrelated
devices and attaches two unrelated drivers.

Both speak at 2.4 GHz.  Bluetooth hops across 79 channels 1600 times a
second, which means it lands on top of your Wi-Fi channel all the time.
Something has to decide who transmits.  Inside the chip, something does.
But it decides better when it knows what the host is doing: which band
Wi-Fi is on, which channel, whether it is associated, whether Bluetooth
is streaming audio or idle.

Two drivers that do not know about each other cannot tell it.

```mermaid
flowchart TB
    W[Wi-Fi driver] -->|register| C[kwx_chip]
    B[Bluetooth driver] -->|register| C
    C --> M[coexistence state machine]
    M -->|off / wifi / bt / shared| W
    M -->|off / wifi / bt / shared| B
```

In kwx the chip is one object, for every driver in the family.  Both functions register with it, and
every event that matters goes into one state machine: Wi-Fi up or down,
band and channel changes, association, Bluetooth present or gone,
Bluetooth activity.  The machine has four states (`off`, `wifi`, `bt`,
`shared`), and each driver applies the result to its own hardware.  How
it applies it depends on the chip.  Two examples:

On the **BCM4331**, Bluetooth is a separate chip wired to the Wi-Fi core
with a serial line called SECI.  `bcht` tells the Wi-Fi microcode when to
yield the air, keeps the Bluetooth side informed of the Wi-Fi band and
channel, and when the link is weak, has the microcode tell the access
point the station is asleep so it holds frames instead of sending them
into Bluetooth's slot.  The difference shows in the results in the
README: with coexistence, packet loss under Bluetooth load drops from
5 % to almost none.

On the **MT7925**, the firmware does the arbitration itself.  `mthm` and
`mthm_bt` keep it fed and share one chip lifetime, so loading, resetting
and unloading one function does not pull the floor out from under the
other.  `sysctl dev.mthm.0.coex_state` shows what the machine sees.

None of this is exotic.  It is what the hardware has expected all along.
The usual driver model just never had a place to put it.

## Where to Go Next

- The manual page of each driver in this repository: `bcht(4)`, `mthm(4)`.
- `include/kwx/coex.h` for the coexistence events and states.
- The [Broadcom](../vendors/broadcom/README.md) and
  [MediaTek](../vendors/mediatek/README.md) installation guides.

The air is still a bus with no arbiter.  The least we can do is stop
running two arbiters on the same chip.
