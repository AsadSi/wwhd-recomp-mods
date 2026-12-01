# v1.0: online co-op

This release makes online co-op 1.0. One player hosts their own Quest Log, and up to three friends join it and
play in the host's world: the story, chests, items, rupees, sea events and monsters are shared, and you see and
hear the others where they are. Co-op is an optional mod (Mods menu, off by default) and is still experimental.

**You need your own copy of the game. Nothing from the game is included in this release:** no game files, no game
code and no keys. The first start prepares the game from your own dump, as described in the README.

**Co-op 1.0 is tested on macOS only.** The Windows and Linux builds of this release pass their automated checks,
but co-op on them is untested for 1.0.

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
- **The other players on the sea chart:** the other players at sea appear on the GamePad's sea chart (its MAP page,
  L to switch) as Link markers, where they are and the way they face, each face in the colour of that player's
  tunic. One off the edge of the chart is shown at its edge.

## Fixed and hardened
- A very large message no longer stalls a player's connection.
- The co-op menu no longer races the game while players join or leave (names and status lines could be read
  half-written).
- What other players send is checked before it reaches your game: their poses, held models, sword trails, rope
  points and item numbers must be within what the game can take, and NaN or infinite numbers are refused. A bad
  field is dropped instead of reaching the game.
- A message that disconnects a guest is accepted only from the host.
- A door another player opens is moved in your game only once that door is fully loaded, and only in the place it
  was opened in (a likely cause of an earlier crash with both players in one interior).
- New automated tests for co-op that run without the game: the network layer, the player poses, and a randomized
  test that feeds both host and guest with random and damaged messages.

## Limits
- At most four players: the host and three guests. A fifth is told the host's game is full.
- Player names are cut to 32 bytes: 32 letters of plain English, fewer with accents or other scripts.
- A guest's saves are off while joined (the host saves). When the host leaves or the connection drops, a guest
  goes back to the title screen.
- Everyone must run the same build.
- What you see of the others is about 60 ms behind them, plus the network's own delay.
- Friendly fire is on.

## Known issues
- Co-op 1.0 was tested with the real game as two copies on one Mac: joining, the other player shown, a dropped
  connection and rejoining, voice chat, shared story progress, and both players in the same interior for several
  minutes without a crash. It has not yet been tested between two computers, and songs, bosses and asking the host
  to be let in have not been tested in this version.
- An earlier version crashed on Windows with both players in the same interior. It did not happen on macOS in 1.0's
  test, and a likely cause is fixed, but it is not known to be gone on Windows.
- Co-op on Windows and Linux is untested for 1.0.
