# VBAN-TEXT provider

DEVICEControl implements VBAN-TEXT as an additional provider for VB-Audio Matrix and Matrix Coconut. This document describes which information is discovered and how device limits shape the browser.

## Connection

Configure the Matrix IP address, destination UDP port (6980 by default), outgoing VBAN-TEXT stream name (Command1 by default), optional incoming reply stream, and optional local reply port (0 by default, chosen automatically). Matrix itself binds its VBAN service to 6980, so a client on the same computer must use a different local port.

A TCP-only tunnel cannot carry VBAN-TEXT packets. Use direct UDP or a tunnel that explicitly transports UDP datagrams.

In Matrix, VBAN must be enabled and the incoming TEXT/Command stream must accept the configured stream name. The provider sends to the configured Matrix address and waits for a valid reply before reporting the connection as confirmed. Matrix returns command results as VBAN-SERVICE packets on the stream `Request Reply`, not as VBAN-TEXT packets. Replies must come from the configured Matrix address. The optional reply-stream setting can be set to `Request Reply`; when blank, the provider accepts the Matrix reply stream automatically. The VBAN protocol does not specify the UDP source port used for Matrix status replies.

## Discovery and controls

On connect, DEVICEControl queries the documented Slot(SUID).Info property for the known Matrix and Coconut slot identifiers. Matrix reports actual input/output channel counts, and only slots that answer are added to the tree. Opening a slot or channel queries its controls on demand. The routing browser opens source channels, destination slots, and destination channels on demand. It never requests the full routing grid, which could contain millions of crosspoints on Coconut.

The provider exposes slot Online/Master/Running status, input/output channel names, per-route gain/mute/phase, route connect/remove actions, and the 64 documented preset patches (name, gain, mute/phase counts, apply/selection status, recall/apply/unapply/select actions). Route existence has no separate documented query. The UI therefore offers an explicit connect-at-0-dB action and remove action; it does not infer a connection from a gain response of -inf.

Writes are not treated as acknowledgements. Displayed values change only after a status reply. Controls recently opened or used are queried in the background at a bounded rate; stale feedback is marked offline. Names reject quotes, backslashes, and control characters because the manual does not document an escaping syntax.

## Metering

The current Matrix manual documents Output(SUID.OUT[j]).Level = ? in dB. Optional metering is off by default. When enabled, only recently opened output meters are polled at 10 Hz. The manual's input-meter request example uses Input(SUID.OUT[...]), which conflicts with the documented input channel naming; this implementation does not guess the input-meter syntax. Metering requires a Matrix version that supports the documented Level query.

## Protocol

The client sends one complete UTF-8 TEXT command per UDP datagram with the 28-byte VBAN header: format byte 0x52, zero fragment fields, UTF-8 flag 0x10, a 16-byte stream name, and a monotonically increasing frame counter. Command payload is limited to 1435 bytes so the complete message remains strictly below the protocol's 1436-byte maximum. Replies are validated and matched to the configured endpoint and outstanding known parameter addresses.

## Primary references consulted

- VB-Audio Matrix User Manual, version x.0.2.9, November 2026: https://vb-audio.com/Matrix/VBMatrix_UserManual.pdf
- VBAN Protocol Specifications, revision 13, September 2025: https://vb-audio.com/Voicemeeter/VBANProtocol_Specifications.pdf
- VB-Audio Matrix Coconut slot list: https://vb-audio.com/Matrix/coconut.htm
