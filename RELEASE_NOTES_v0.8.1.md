# DEVICEControl 0.8.1

This patch release provides a Windows x64 package. The release workflow checks
and publishes Windows x64 only; the regular CI workflow remains cross-platform.

## Fixed
- Decode Matrix VBAN-SERVICE `Request Reply` packets so command status feedback,
  device discovery, and the connected state work correctly.

## Included
- Native VBAN-TEXT provider alongside Ember+ for VB-Audio Matrix and Matrix Coconut.
- Configurable Matrix IP, UDP destination port (default 6980), command stream,
  optional reply stream, and automatically selected local reply port.
- Bounded slot discovery and lazy browsing of names, routing gain/mute/phase,
  preset patches, and optional output metering.
- Existing Ember+ remains the default provider for older settings and projects.

See `docs/VBAN_TEXT.md` for setup and protocol details.
