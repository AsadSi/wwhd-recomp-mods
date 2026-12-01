# v1.0: online co-op

This release makes online co-op 1.0. One player hosts their own Quest Log, and up to three friends join it and
play in the host's world: the story, chests, items, rupees, sea events and monsters are shared, and you see and
hear the others where they are. Co-op is an optional mod (Mods menu, off by default) and is still experimental.

**You need your own copy of the game. Nothing from the game is included in this release:** no game files, no game
code and no keys. The first start prepares the game from your own dump, as described in the README.

**Co-op 1.0 is tested on macOS only.** An earlier 1.0 build passed the Windows and Linux automated checks, but
co-op on them is untested for 1.0.

## How to start
1. Everyone downloads this release (the same one: a different build is refused) and sets it up with their own
   copy of the game.
2. **Host:** Mods > Online co-op > Host, switch it on, load your Quest Log. The default port is 7777 (UDP).
3. **Guests:** Mods > Online co-op > Join, enter the host's address (its Tailscale name or IP), switch it on and
   load any Quest Log. The host's world comes in and you are set down beside the host.

We recommend playing over Tailscale (or another VPN): then nothing needs to be forwarded on your router. The
full guide, with everything that is shared and every limit, is `docs/online-coop.md` in the repository.

## Security
Co-op has no login and no encryption. Players are known only by address and port, and the only check is that
everyone runs the same build, which anyone with this release has.

- Anyone who can reach the host's port can join while co-op is on and a slot is free. They can do what a player
  can do: open chests, change the shared story and items (which the host's Quest Log saves), hit other players,
  and hear you if voice chat is on. A player who joins is sent a copy of the host's game as it is.
- What is sent, voice included, can be read by anyone on the network path.
- Over Tailscale or another VPN, only the devices you let in can reach the port, and the traffic is encrypted.
- If you forward the port on your router, it is open to the whole internet. Switch co-op off when you stop
  playing, remove the forward afterwards, and keep a copy of your Quest Log.

## New
- **The other players on the sea chart:** the other players at sea appear on the GamePad's sea chart (its MAP page)
  as Link markers, where they are and the way they face, each face in the colour of that player's tunic. One off
  the edge of the chart is shown at its edge. Show the GamePad screen (Display: its own window or
  picture-in-picture) and press the game's L button; the MAP page is there once you have the Pirate's Charm
  (early in the story).

## Fixed and hardened
- A very large message no longer stalls a player's connection.
- The co-op menu no longer races the game while players join or leave (names and status lines could be read
  half-written).
- What other players send is checked before it reaches your game: their poses, held models, sword trails, rope
  points and item numbers must be within what the game can take, and NaN or infinite numbers are refused. A bad
  field is dropped instead of reaching the game.
- A message that disconnects a guest is accepted only from the host.
- A door another player opens is moved in your game only once that door is fully loaded, and only in the place it
  was opened in (one suspected cause of an earlier crash with both players in one interior).
- New automated tests for co-op that run without the game: the network layer, the player poses, and a randomized
  test that feeds both host and guest with random and damaged messages.

## Limits
- At most four players: the host and three guests. A fifth is told the host's game is full.
- Your name can be up to 31 bytes: 31 letters of plain English, fewer with accents or other scripts.
- A guest's saves are off while joined (the host saves). When the host leaves or the connection drops, a guest
  goes back to the title screen.
- Keep the host's computer awake with its screen unlocked: if the host's game stops (sleep, screen lock), the
  guests lose the connection and go back to the title.
- Everyone must run the same build.
- What you see of the others is about 60 ms behind them, plus the network's own delay.
- Friendly fire is on. Another player's bombs are real bombs and can take your last heart.

## Known issues
- Co-op 1.0 was tested with the real game as two to four copies on one Mac (`tools/coop-smoke.sh`): joining (a
  fifth player is refused), the other players shown, a dropped connection and rejoining, a bad network, voice chat
  getting through, shared story progress and chests, a song, monsters, asking the host to be let in (A and B), a
  guest and the host running out of hearts, a host cutscene, both players in the same interior, and 30 minutes in
  a dungeon without a crash. The other players on the sea chart were checked by eye.
- It has not yet been tested between two computers, or with bosses.
- All of these checks passed again on the final build. How the others sit on the sea's waves was only looked at
  in a few screenshots.
- An earlier version crashed on Windows with both players in the same interior. It did not happen on macOS in 1.0's
  tests, and one suspected cause is guarded against, but it is not known to be gone on Windows.
- Co-op on Windows and Linux is untested for 1.0.
