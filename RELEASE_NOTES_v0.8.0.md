# DEVICEControl 0.8.0

This release provides a Windows x64 package. macOS and Linux remain covered by
the regular CI workflow and are not included in this release.

## Added
- Added a native VBAN-TEXT provider alongside Ember+ for VB-Audio Matrix and Matrix Coconut.
- Added configurable Matrix IP, UDP destination port (default 6980), send/reply stream names, local reply port, and optional output metering.
- Added bounded background discovery of Matrix slot channel counts and lazy browsing of channel names, routing gain/mute/phase, and preset patches.
- Added VBAN-TEXT protocol and loopback provider tests.

## Compatibility
- Existing Ember+ remains the default provider for older settings and project files.
- Existing provider and panel paths remain stable. New VBAN settings are optional project fields.
- No complete Coconut routing grid scan is performed.

See docs/VBAN_TEXT.md for setup, status feedback, discovery limits, and metering details.
