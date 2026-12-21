# DiiscordU Voice

Discord voice calls and message notifications **inside Wii U games**. An [Aroma](https://aroma.foryour.cafe/) (WUPS) plugin, and the companion of
DiiscordU: there is no login screen, it uses the account DiiscordU already saved.

**Status: 1.0.0-beta.** Tested on one console, mainly in Mario Kart 8.

> **Read this first.** Discord's Terms of Service do not allow third-party clients for user accounts. Using this can get an account
> limited or banned. Use a throw-away account.

## Features
- Join DM and server voice channels from the plugin menu; mute, deafen, per-person volume, echo cancellation, mic gate and delay settings.
- Popups and a chime for DMs, incoming calls and (optionally) server mentions.
- **Latest messages** page: the last 6, with quick replies, "Mute this source" and "Join the call".
- Optional permanent status popup (call, people, mic state, time; or unread count).

## Requirements
- A Wii U running Aroma.
- DiiscordU, signed in once.
- The **AudioBridge** module (`homebrew_audiobridge.wms`).
- The **NotificationModule** (`NotificationModule.wms`) for popups.

## Install
1. Copy `diiscordu_voice.wps` to `sd:/wiiu/environments/aroma/plugins/`.
2. Put the two modules in `sd:/wiiu/environments/aroma/modules/`.
3. Start a game and open the Aroma plugin menu (L + D-pad down + Minus) > **DiiscordU Voice**.

It is off in system applications such as the Wii U Menu. To build it yourself, see [BUILDING.md](BUILDING.md).

## Menu
| Page | What is there |
|---|---|
| Pick a voice channel | **Server**: Left/Right steps, A opens. **Voice channel**: A joins, X mutes, Y leaves. **Library**: Y reloads |
| In the call | mute, deafen, mic level, people (A mutes someone for you, X/Y volume), leave |
| Sound | volumes, mic gate, max mic delay, echo cancellation, output |
| Notifications | what to notify, popup, sound and volume, @everyone, quiet in a call, status popup, muted sources |
| Latest messages | Left/Right picks an action; it runs **when you close the menu** (lines marked `->`) |
| Account and privacy | account, online status, console icon, DM ringing |
| More options | bad connection mode, idle time, logs |

Message notifications are **off by default**. They keep a Discord connection open during the whole game, which costs RAM.
They start about a minute after a game boots.

## Files on the SD card
| File | Purpose |
|---|---|
| `wiiu/apps/DiiscordU/voice_plugin.json` | settings (DiiscordU's own files are never changed) |
| `diiscordu_voice_replies.txt` | your quick replies, one per line, up to 8 (created the first time) |
| `diiscordu_voice_muted.txt` | muted sources |
| `diiscordu_voice_log.txt` | only when **More options > Write plugin log** is on |

## Reporting a problem
Turn the plugin log on, reproduce the problem and attach `diiscordu_voice_log.txt`. It contains no message text or tokens; IP addresses are
removed and Discord ids shortened. Read it before posting anyway: error texts and timings are in there.

## Known limits
- **Memory:** about 2.3 MB stays loaded in every title, plus more during a call or with message notifications. Heavy games or many plugins can run short.
- A game that owns the microphone leaves you listen-only.
- Game audio is not filtered out of your microphone. Raise the mic gate if others hear the game.
- Some delay when you talk, more in busy games.
- No typing: replies come from your list.
- The Wii U font cannot draw many Unicode characters and emoji.
- Stage channels are listen-only.
- It reads the console's OTP (through libmocha) to decrypt DiiscordU's saved login, as DiiscordU does.

## How it saves RAM
Lists are one menu line you step through, loaded only when looked at. Discord's large login payload is scanned as a stream instead of being
parsed into memory. Call buffers are allocated on joining and freed on leaving. Video is left out of requests.

## Licence
[GPL-3.0](LICENSE), the same as DiiscordU, which follows Tricord. Third-party code is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
The released `.wps` is built from this repository plus DiiscordU's sources with the patches in `patches/`.
