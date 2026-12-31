# MIDI drums through the normal launcher

The SDK owns MIDI input and player routing. GXNova Launcher owns device discovery, mapping, monitoring and saved settings. RB2 selects the Rock Band four-lane profile. No game-specific input factory is needed.

## First-time setup

1. Connect/power the drum module and open the normal Rock Band 2 Launcher.
2. Open Controls and select the MIDI module. Turn on Play drums with it.
3. Hit each pad/cymbal. Its row lights up and is selected; choose Red, Yellow, Blue, Green, Kick or None. Multiple note aliases of the same piece are grouped. Previously unknown notes get their own row.
4. Adjust the least strength if soft hits do not count. Settings save automatically.
5. Press Play. The launcher closes its MIDI monitor before starting any game process, including shader preparation.

The MIDI kit and keyboard are player one; a connected guitar is another independent player. The enabled kit supplies drum capabilities even while the keyboard is used, so it cannot become a guitar during menu navigation. Default drum keyboard controls are Enter for Start/pause, arrows to move, K to select and D to go back. The normal Keyboard page can change them.

The default map is GM-based and is not a preset for every module. On the locally tested Nitro Max, cymbal notes 49 and 51 needed Blue and Green respectively. Use the live rows to verify the module's actual assignments rather than assuming a model-specific preset.

## Versions and saved configuration

The development branch pins the tested SDK and launcher commits. Independently installed binaries are also checked: the launcher reads the runtime's versioned MIDI capability without executing it. An old/unsupported runtime gives an unavailable-MIDI explanation; a future settings schema is read-only. Existing controller setup and saved MIDI text are retained.

MIDI settings are flat keys in `rb2.toml`, not table headings or the rewritten `rb2_options.toml`:

```toml
midi_drums_config_version = 1
midi_drums = "Alesis Nitro Max:layout=rock_band,49=blue,51=green,least=10"
```

The launcher writes these itself. Keeping them in the base config lets an older launcher save its known options without deleting MIDI setup. The pre-contribution prototype's `rb2_midi_*` settings are replaced by the shared SDK protocol; those prototype keys are not a released compatibility format.

## Implementation and limits

The input/settings helper is shared between the SDK and launcher. Configured MIDI drivers are added by the SDK before focus/overlay callbacks are attached. The WinMM callback performs bounded, allocation-free state work under the driver's mutex; shutdown does not hold it during WinMM calls. Positive Note On triggers a pulse, immediate/missing Note Off cannot leave pads held, stale/full queues do not lose a fresh hit, and blocked input is cleared.

This first backport is Windows-only. It supports standard drum lanes and a velocity threshold, not per-hit accent strength, pro cymbal flags or hi-hat pedal state. Connect before launch; reconnect/recovery needs restarting. One primary menu keyboard follows the primary MIDI kit. Other modules and multiple MIDI kits need hardware validation.

## Validation

The SDK's Catch2 input tests cover button values, timing/release edges, channel/velocity filtering, transactional maps, queues, blocked input, serialized launcher settings and independent guitar/kit assignment. The launcher tests cover old/current/future runtime capabilities, unsupported layouts, stale future-schema saves, and preserving configuration comments, quoted keys, BOMs and line endings. See each dependency's tests/midi folder.

The earlier game-local prototype passed physical Nitro Max Freestyle tests including kick, rapid snare, simultaneous snare+kick and menu navigation. Repeat a physical smoke test after the SDK move. Full-song timing/scoring and simultaneous two-player gameplay remain unverified until tested.

## Contribution dependencies

This development branch pins commits in davececere/rexglue-sdk and davececere/GXNovaLauncher, both on feature/midi-drums, so a recursive checkout can obtain the in-flight changes. Gitlinks identify exact commits; branch hints do not float normal submodule updates. Do not use `git submodule update --remote` when reproducing the tested build.

The SDK contribution is a backport to the input API pinned by RB2 (31d39939), not a port of RB2 to SDK main's newer HID API. Confirm the maintainer's desired backport target before opening the SDK PR. The launcher contribution targets current GXNova main and keeps the existing SDK-owned reader and shared setup UI. RB2's update also moves its older launcher pin to GXNova 4.5, which ships a separate gxnova.dll; package the host, DLL, and current notices together.

Land/review the SDK and launcher changes first, then change RB2's gitlinks to the accepted upstream commits and restore upstream submodule URLs before its upstream merge. The runtime capability and config-version guards are still needed because installed launchers and games can be upgraded separately. These guards protect MIDI setup; they do not promise arbitrary compatibility between unrelated launcher/runtime releases.
