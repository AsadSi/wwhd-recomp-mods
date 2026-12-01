# Online co-op (experimental)

One player hosts their own Quest Log; up to three friends join it and play in the host's world. Everyone runs
their own copy of this port, built from the same commit (a different one is refused), with their own copy of
the game. Co-op is still experimental: read [What has been tested](#what-has-been-tested).

> [!WARNING]
> Co-op has no login and no encryption. Anyone who can reach the host's port can join. Play over Tailscale (or
> another VPN), and read [Security](#security-before-you-forward-a-port) before you forward a port.

## How to play
- **Host:** Mods > Online co-op > Host (port 7777), switch it on, load your Quest Log.
- **Guest:** Mods > Online co-op > Join, enter the host's address (an IP, or a Tailscale name), switch it on,
  and load any Quest Log: the host's world comes in, and you are set down beside the host.
- **Play as** (Mods > Online co-op): Link, Tetra, Medli or Princess Zelda, for you and as the others see you.
- **Go to a player** (Mods > Online co-op, a button per player): you are taken beside them.
- The host's UDP port (7777 unless you change it) must be reachable from the guests. On a VPN such as Tailscale
  nothing else is needed, and that is the way we recommend.
- Two to four copies on one Mac, for testing (a build from source, not a release): `tools/duo.sh`
  (`PLAYERS=3 tools/duo.sh`; `tools/duo.sh stop`); the automated checks: `STATE_FILE=<a state> tools/coop-smoke.sh`.

## Security: before you forward a port
- Co-op has no login and no encryption. The players know each other only by address and port. The only check is
  that everyone runs the same build, and anyone with the same release has that.
- So anyone who can reach the host's port can join while co-op is on, as long as a slot is free. They can then do
  what a player can do: walk around your world, open chests, change the shared story and items (which the host's
  Quest Log saves), hit other players, and hear you if voice chat is on. When they join, they are sent a copy of the
  host's game as it is.
- What is sent, voice included, can be read by anyone on the network path.
- **We recommend Tailscale** (or another VPN): only the devices you let in can reach the port, and the VPN encrypts
  the traffic. Nothing needs to be forwarded on your router.
- If you forward the port on your router anyway, it is open to the whole internet, not just your friends. Switch
  co-op off when you stop playing, remove the forward afterwards, and keep a copy of your Quest Log.

## What is shared
- **The other players** as Link in their own tunic (green, red, blue, purple), or as the character they play
  (Tetra, Medli or Princess Zelda), with their animations, sword and items, shown in the same room as you, and you
  hear their sword, steps and voices where they are (Tetra, Medli and Zelda in their own voices). Players push each
  other, and a player who is hit flashes red on everyone's screen. Doors they open, open for you too.
- **Their items:** you see what they hold, throw and fire (bombs, the boomerang, arrows, the hookshot's chain, the
  grappling hook's rope). Their bombs warn before they go off, then go off in your game too: they hurt you if you're
  close, and break what they reach.
- **Medli flies:** played as Medli, A in the air takes off and flaps; the others see her wings.
- **The story and items:** story events, chests, switches, pickups, small keys and dungeon items, sunken
  treasure, items (the bags included), songs, pearls, the Triforce, charts and maps, heart containers, and the
  magic meter, wallet, quiver and bomb bag upgrades. Your own: your current hearts, magic, arrows and bombs, what
  is in your Spoils, Bait and Delivery bags, and what is in your bottles.
- **Rupees:** what any player picks up, everyone gets. Each player still has their own rupees (the wallet size is
  shared), and what you spend comes out of yours alone.
- **Tetra's ship:** the host sails, guests walk her deck and fire her cannon.
- **Boats and the raft:** everyone sails their own King of Red Lions and sees the others' boats; with the raft mod
  on, the host's boat tows the raft and everyone can stand on it.
- **The sea chart:** the other players at sea appear on your GamePad's sea chart (its MAP page) as Link markers,
  where they are and the way they face, each face in the colour of that player's tunic. One who is off the edge
  of the chart is shown at its edge. To see it, show the GamePad screen (Display: its own window or
  picture-in-picture) and press the game's L button (your controller's L, or the key bound to it in Controls),
  which switches between Items and the map. The MAP page is there once you have the Pirate's Charm (Tetra gives
  it to you early in the story).
- **Sea events and monsters:** the host's sea events, and every placed monster, the same on every screen. Anyone's
  hits count, and a monster killed stays dead for whoever comes later (until everyone has left that place).

## Limits
- At most four players: the host and three guests. A fifth is told the host's game is full.
- Your name can be up to 31 bytes: 31 letters of plain English, fewer with accents or other scripts.
- A guest's saves are off while joined (the host saves). When the host leaves or the link drops, a guest goes
  back to the title screen.
- Keep the host's computer awake with its screen unlocked: if the host's game stops (sleep, screen lock), the
  guests lose the connection and go back to the title.
- What the other player opens, unlocks or breaks (chests, locked doors, bomb walls, boulders, ladders, hammer pegs)
  changes for you too, even in the room you are in.
- The tunic colours are for the hero's clothes; in Link's casual clothes all players look alike.
- If a guest runs out of hearts, they come back beside the host (a fairy in a bottle still revives them first).
  If the host runs out of hearts (Game Over), every guest is brought back beside the host once the host continues.
- A cutscene on the host's game plays on the guests in the same room too. Guests who are elsewhere are brought
  beside the host after it.
- Going into a house, cave or dungeon the host isn't in asks the host first (A lets you in, B sends you back beside
  them; no answer in 30 s counts as no).
- What you see of the others is about 60 ms behind them, plus the network's own delay.
- Friendly fire is on: a sword hit or an arrow on another player costs them half a heart (a heart for spin and jump attacks)
  and knocks them back, but never takes their last quarter heart. Another player's bombs are real bombs: they hurt
  you as the game's own do and can take your last heart.
- **Voice chat** (Mods > Online co-op > Voice chat): the others hear you when you're near them, louder the closer
  you are. Off until you switch it on; the first time, the system asks for the microphone.

## What has been tested
- Co-op 1.0 is tested on macOS only. An earlier 1.0 build passed the Windows and Linux automated checks, but co-op
  on Windows, Linux and Android is untested for 1.0.
- A tester ran an earlier version on Windows, on one computer and between two over a VPN: joining, the other
  players, chests, switches and the story worked, but both players being in the same interior crashed the game.
  One suspected cause is guarded against in 1.0, but the crash is not known to be gone on Windows. In an earlier
  version too, a Mac host and a Linux guest joined in a test on one Mac.
- 1.0 was tested with the real game as two to four copies on one Mac (`tools/coop-smoke.sh`): joining (a fifth
  player is refused), the other players shown, a dropped connection and rejoining, a bad network, voice chat
  getting through, shared story progress and chests, a song (the others hear it), monsters (a guest's kill counted
  in the host's game), asking the host to be let in (A and B), a guest and the host running out of hearts, a host
  cutscene, both players in the same interior, and 30 minutes in a dungeon without a crash. The other players on
  the sea chart were checked by eye.
- Not yet tested in this version: two computers, and bosses.
- All of these checks passed again on the final build. How the others sit on the sea's waves was only looked at
  in a few screenshots.
- The checks on what other players send are covered by automated tests that run without the game.
