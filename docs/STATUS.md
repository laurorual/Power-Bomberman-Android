# Status

**Phase 1 (proof).** Everything builds: box64 for Android with the glibc layer, pbshim's Android backend, libpbhost, libpbapp,
OpenAL Soft, a first app. Nothing has run on a phone yet.

## Next
1. Pair the phone (user), `tools/phone.sh probe`, install, copy the game, first start; fix box64 until the title screen shows.
2. Sound and a battle with the touch pad.

## Build
`tools/build-box64.sh` (`--keep` for a quick rebuild), `build-shim.sh`, `build-native.sh`, `build-openal.sh`, then `apk.sh`.

## T3 queue
Empty.

## Decisions for the user
See PLAN.md.
