# Player experience audit

A normal build starts from the controller-driven title path. Only a separate
`HARNESS=1` build can read the measurement marker. Its scripted match skips
sign-in and setup. See the build 211 measurements for scripted four-player performance.
Builds 224, 243, 244, 245, 247, 248, 249, 250, 251, 252, 253, 254, 255, 256, 257, 258, 259, 260, 261, 262, 263, 264, 265, 266, 267, 268, 269, 270, 271, 272, 273, 274, 275, 276, 277, 278, 279, 280, 281, 282, 283, 284, 285, 286, 287, 288, 289 and 290 exercised the menu path with process-local input.

## Current player path audit through build 290

The ordinary XBE loads settings and profiles before opening the title.
Only an idle title can open a recording after the 5,400-tick countdown.
That recording runs with a separate game object and no signed-in profile.
The Arcade character screen requires everyone to have been ready on
the preceding update and remain ready when the host presses A or Start.
A simultaneous back command cancels acceptance. The confirmation that
readies the final player cannot also launch the match.

The original user reports still need an ordinary controller session.
Verify a cold boot, controller ownership, sign-on, cancellation, every
setup page and intentional start, then recoil, muzzle flash clearing,
pause, save recovery and the physical reset chord. Check the
idle recording separately from a user-started match. These source
checks establish neither runtime behavior nor displayed frame timing.

### Verification coverage through build 290

The seven earlier acceptance areas are broad and unequal. All seven have partial
hardware evidence. None has passed every acceptance check. Tests supplied
controller samples inside the game and kept save data isolated.

| Area | Observed on Xbox | Still open |
|---|---|---|
| Startup and menus | Boot to four-seat Arcade setup, Story Tomb Easy start, character and team selection | Other modes, original colors, transitions and full menu comparison |
| Accidental launch | Four-seat Arcade rejected repeated Start at game type, simultaneous host Start and guest Back, and held Start after reconnect | Physical hotplug and other modes |
| Dashboard reset | Simulated split chord rejected and port 4 chord exited setup | Physical triggers plus Back and Black from title, setup, play and pause |
| Controls | Inversion and Auto Aim persisted through reboot, simulated disconnect and release gate worked, manual sight and crouch recorded on all four seats | Physical ports, stick feel, layouts, vibration and hotplug |
| Weapon motion | Mauser and Arcade pistol flash cleared with recoil on consecutive ticks, paired pistol releases and reloads counted | See QA 291 for all weapons. Physical feel, complete effects and sound synchronization remain open |
| Pause and progression | Pause, waiting views, setup, Cancel, resume, preference reload, Arcade results, individual approvals, declined saves, profile and settings recovery on E, isolated MapMaker recovery on F, fresh launch into saved Duplex and return to setup | Awards, mission progression, unlocks and physical storage faults |
| Rendering and sound | Tomb and Chinese gameplay captures, displayed intervals, user-confirmed audible playback and stream counters | External video, other maps and modes, sustained performance |

### Build 323, MapMaker fixtures and characters blocking light

Reconvert levels for levels/tileglow.xlg. Compared 211 steady and six
flickering records against OB.PAK. Placed lamps use each tile's transform
and room range. Steady lamps use the tile tint. Each view tests the
visible character poses against the rays used for lamp visibility.

* QA 323 at 480p reloaded generation two of Duplex with isolated saves.
  The crossing and pause images show the room and illuminated ceiling
  fixtures. The run recorded 236 lamp draws and no character obstructions.
* QA 324 used the same code at 720p with four simulated players on
  level 14. The views recorded 0, 1470, 961 and 5 lamp draws. Character
  geometry blocked 22 individual rays. Reviewed gameplay, pause and
  character selection before, during and after the upper right shutter.
  Four views stayed separated and the character returned after the wipe.
  The captures do not isolate the precise frames of the blocked rays.

Both tests returned to the debug shell by warm reboot. Separate sun
flares and exact depth agreement remain unverified.

### Xbox builds 321 and 322, steady and flickering room lights

Reconvert levels for levels/glows.xlg before installing the new XBE.
The original room graph retained light colors for shading actors but
omitted the glow geometry. The installer now preserves the source room,
center, four corners, normal, direction flag and RGB for 601 type-zero
and 80 type-two lamps. Compared all records against BG.PAK. All other
converted level files matched the earlier installation byte for byte.

partGfx at 0x26242c flickers type two on a 1 in 32 roll, sets 160 and
adds eight up to 255. Each player's glow combines the previous and
current angular visibility with the shared lamp brightness. The native
pass uses the nine point weights from 0x26261c, the glow_128 texture
and the smaller white core for colored lights from zbtestGfx.
Collision rays approximate the original depth probes. Dynamic occluders,
split screens, MapMaker tiles and separate sun flares still need review.

QA 321 exposed zero steady brightness. QA 322 restored the full 255.
Inspected four 480p captures each from Cyberden and Tomb. Cyberden
reported 1704 glow submissions with no flicker. The ceiling fixture
reached the right screen edge at tick 76. Tomb reported 692 submissions
and 72 dips in 2151 rolls. The wall torch was centered at (373,235)
with brightness 168 at tick 1145 and (273,92) at 255 at tick 1200.
Both runs returned to XShell with XBDM. Removed temporary test files
and verified the installed 54540-byte light table by readback.

The first Story random mismatch remains at tick five in both levels.
Cyberden ended at 1657 of 3612 ticks. Tomb completed all 3619 ticks
with 3241 random corrections. The glow change does not resolve replay
accuracy.

### Xbox build 320, player wall slides

In moveTestDoSlide the branch at 0x27dbe4 separates local players
from other actors. Player retries must advance along the requested
direction. The third sweep projects the remaining displacement onto
the second slide direction. The final test at 0x27debc through
0x27df54 compares squared horizontal travel against 0.00001, or
0.000001 after a third sweep. Contact normals with a dot product
below 0.9 raise that limit to 0.0001 when both impacts are present.
The Xbox player path now applies those tests and clears discarded
glass crossings. The bot path keeps its existing behavior.

QA 320 ran original recordings 1 and 4 at 480p with a shortened
title wait. Cyberden logged 373 contacts and discarded 65 small
movements including one corner stop. Level 5 logged 76 contacts
and discarded nine small movements with no corner stops. Inspected
six captures showing pickups, moving views, enemies and weapon changes.
Deaths still ended playback at 1657 of 3612 and 1544 of 3604 ticks.
The first random mismatch was at tick five in both. These results
confirm the new paths ran. Exact collision and combat agreement with
the original remains unverified. Warm reboot restored XShell and XBDM.
Removed isolated test files after readback.

### Xbox build 319, recorded movement timing

replayTick at 0x202e44 reads the elapsed ticks for each recorded
update. playerTick uses that interval for turn, pitch, acceleration
and displacement at 0x2821d0, 0x28228c and 0x282808 through 0x282924.
The port previously recalculated the stick response for every expanded
tick. Apply it once per input record and sweep the resulting velocity
on each physics tick. Live play still samples movement every tick.
The inputPlans log counts movement decisions while alive and movable.

QA 319 shortened the title wait and rotated all seven unmodified
input tracks on Xbox at 480p. No dismissal buttons were sent. Compared
the movement counter with record boundaries through the final tick.

| Recording | Level | Played / recorded ticks | Movement updates | Random corrections |
|---|---:|---:|---:|---:|
| Story 1 | 14 | 1670 / 3612 | 1664 | 1456 |
| Story 2 | 23 | 3619 / 3619 | 3600 | 3079 |
| Story 3 | 2 | 3309 / 3629 | 3294 | 2734 |
| Story 4 | 5 | 1544 / 3604 | 1540 | 1187 |
| Arcade 5 | 14 | 3605 / 3605 | 2323 | 2734 |
| Arcade 6 | 10 | 3605 / 3605 | 2086 | 3006 |
| Story 7 | 27 | 3172 / 3614 | 3161 | 2431 |

All five Story update counts matched the consumed records. Four ended
in death. Recording 1 still faced a pillar while ejecting a casing at
tick 905. Recording 2 ended facing a wall beside crates. Arcade skips
movement while dead. Recording 5 showed a death by R108 at tick 905,
a low death camera at 1505 and another death by R108 near the end.
The first recorded Use press occurs at 2113. The two Arcade logs show
one and four respawn requests respectively. Inspected 24 gameplay
captures. Route and combat accuracy remain open for all seven.
Warm reboot returned to XShell with XBDM. Removed the isolated QA files.

### Xbox builds 317 and 318, Last Stand and gameplay borders

bossMainLoop at 0x200a48 draws four black borders per player after
the HUD. Restored their inclusive coordinates from playerSetWindow
and dlFillRectangle. Checked the twelve 640 by 480 captures from QA
317. The outer two rows and columns and rows 238 through 243 were
black on every view pair. Other splits and output sizes still need
a direct border check.

QA 317 drove two local players through all four Last Stand arenas.
Controlled hits cleared the first wave, then the next wave started
before controlled player or base damage ended the round. Checked
gameplay, bonus and result images on each. The time bonus on Mansion
was 1,071. Base bonuses were 4,000 on Planet-X, 3,000 on Warzone and
1,000 on Chemical Plant. All eight updates succeeded. The Xbox now
has gameplay captures from all 18 Arcade arenas across these batches.
This does not establish all viewpoints, modes or duration on each.

The results showed individual points, but the HUD displayed the sum
on both halves. Planet-X showed 8,080 instead of 4,050 and 4,030.
hudLSScoreGfx reads the actor score at 0x2b1944. Build 318 uses that
score in Last Stand and preserves teamGetScore behavior elsewhere.

QA 318 on Planet-X assigned the first wave's assisted hits to player
one and the second wave's to player two. The HUD showed 10 and 0,
then 4,080 and 4,000, then 12,080 and 12,130 after the 8,000-point
second bonus. Phase 3 began and all four bases were destroyed. Both
five-digit scores matched the results. Both save approvals succeeded.
Both runs preserved Story times and bank checksums and ended with a
warm reboot to XShell and XBDM. Later waves and unassisted balance
remain unverified.

### Xbox build 316, room edges and Escort

The original bgGfx sets a viewport clip at 0x2569e8 and checks the
room rectangle for visibility at 0x256b08. Bank room 19 owns doorway
trim extending past the portal into room 18. Use the viewport for
room sections, surfaces and their decals. Keep portal traversal and
the existing object and actor clips.

Replayed Bank starts 297 and 384 on hardware. Reviewed the garage
doorway from room 18. All 116 exposed background pixels in the corner
(x 397 through 409, y 56 through 78) now show trim. Two rows between
players still showed the level clear color. This is a separate border
issue. On Spaceship, controlled exterior cameras showed the moving
ships from two angles. Their full cycles and materials remain unaudited.

On Chemical Plant the protected escortee followed all 10 route entries
without injected positions. Both players saw DEFENDERS Win. The host
had Restart and Quit and the guest saw the waiting prompt. The Bank
and Spaceship rounds were bounded early exits. All six updates saved,
both checksums passed, and all Story records survived. Warm reboot
returned to XShell with XBDM.

### Xbox QA 312 and build 315, Arcade arenas and exterior scenery

QA 312 reloaded every solo Hard time and ended seven two-player matches.
Spaceship then stopped in placement before gameplay. The original room
bounds do not intersect model 267 at its authored position. Requiring
every prop to belong to a room rejected that exterior object.

Build 315 draws roomless, unlit, non-solid exterior scenery with a
world-space transform and ordinary depth testing. Pickups, doors and
collision props still require rooms. Models 266, 267 and 269 translate
from their authored origins using the rates and amplitudes from
0x27add8, 0x27aeb0 and 0x27af08. All three registered on Xbox and
Spaceship reached gameplay. Both corridor views and results were
reviewed. These cameras do not establish the exterior animation or
the separate ship 265, hologram and laser behavior.

Reviewed both views and results for each of the following. Test-only
controls and saves were isolated. All 26 updates succeeded across
13 matches. Both banks passed checksums after each run and solo and
co-op times were unchanged. Both warm reboots returned to XShell.

* Site and Castle capture, Village and Compound KnockOut. Assisted
  pickups and deliveries ended each game with Red 1, Blue 0.
* Cyberden and Mall BagTag. Short timer, Brown Zombie and A won
  respectively. Other actors could take and hold the bag.
* Graveyard, Streets, Bank, Spaceship, Docks and Spaceways Escort.
  Protected escortee, bounded exits only. Bank was visited twice.
  Full route completion remains open.

Bank QA 312 shows background through the top right corner of the
garage doorway from room 18. Original room 19 triangles project past
the right edge of the connecting portal. The different start on QA
315 did not retest that view. Keep the doorway issue open.

### Xbox QA 311, solo Hard unlocks on build 302

Starting from the QA 310 isolated profiles, A selected solo Hard for
all nine Story missions. Contacts with objective pickups and delivery
points were assisted only during item collision checks. All nine
missions reported completion with a new best. The available Arcade
count rose from 9 to 18 by exactly one arena on each clear. Reviewed
the new Arcade level notification and all nine post-mission selectors.
Each displayed Mission Complete, the previous Easy time, a blank Normal
slot and the new Hard time. These times reflect the scripted contacts.

Both profile banks passed checksums. All nine solo Hard times matched
their round logs. All other solo and co-op times stayed unchanged. The
console warm reboot returned to XShell with XBDM. QA 312 then loaded
the profiles in a fresh process and reported 18 available arenas.

### Xbox QA 309 and 310, two-player Arcade on build 302

Both batches used isolated saves, in-process controls and assisted
objective contacts. We reviewed both halves of the gameplay captures
for all five modes. QA 309 logged a misleading "unintended host edge"
because the old Story script expected tick 95. All five launches had
both seats ready and an intentional host A press. QA 310 removed that
test-only timestamp assumption.

* Tomb BagTag ended at the shortened 450-tick limit. The carrier had
  385 possession ticks. Both results panels displayed 0:06 against 0:00.
* Tomb KnockOut and Capture the Bag each ended on one delivery at tick
  236. Both KnockOut views showed Red 1, Blue 0. A reused capture slot
  missed the Tomb Capture the Bag results. QA 310 separated the slots
  and checked Chinese. The carrier saw "Got the bag!" while the other
  player saw "Your bag has been stolen!" Both saw Red 1, Blue 0.
* Chemical Plant Escort and Last Stand first exercised early exits.
  In QA 310 controlled hits killed the escortee. Both views reported
  the death and a defender loss. Last Stand showed Phase 1, then base
  damage triggered BasesLost and Game Over on both halves. Only the
  host had Restart and Quit. The guest saw the waiting message.

All 16 individual save approvals succeeded, generations 105 through
120. Both launches reloaded all 18 mission rows for A and AA including
Normal co-op records. The full solo and co-op tables were unchanged
after each batch and both bank checksums passed each time. Both warm
reboots returned to XShell with XBDM. Winning Escort, extended waves,
unassisted play and remaining arena coverage are still open.

### Xbox QA 307–308, two-player Story on build 302

QA 306 selected one seat before the title finished opening and was
stopped. The replacement scripts confirmed two seats before sign-on.
They used disposable profiles, process-local controller samples and
assisted objective touches. No player build changes were needed.

* Hard, all nine missions. Player 2 delivered every objective. Both
  players received the best-time flag in each results log. Both approved
  the first eight saves. On the last mission A approved and AA declined.
  The next launch loaded all nine Hard records for A and eight for AA.
  All 18 reloaded solo and co-op entries matched the saved profile bank.
* Normal, all nine missions. Controlled hits eliminated one player at
  tick 40, alternating the survivor across the batch. The other player
  delivered the objective. Both accepted the update. Each time only the
  survivor earned a new record. The latest bank after each batch matched
  the expected co-op table across all profiles and all difficulties.
  The complete solo table stayed unchanged. Both copies passed checksum
  validation after each run. Normal was checked on disk only.

Reviewed both players' opening views on every Hard mission. The Tomb
and Cyberden Normal captures show each half in turn displaying Game Over,
then Statistics while the survivor kept playing. Results show Level
Completed for both and New Best Time only for the survivor. This does
not establish unassisted traversal, physical input or exact timing.
The console returned to debug XShell and temporary files were removed.

### Build 302, damage to wooden crates and casks

The model dispatch at 0x268d38–0x268e44 assigns crateDamage to 195,
200, 288 and 293. The metal variants 291 and 292 have a no-op callback.
The wooden variants change shells above 1 and above 2 damage. The last
transition removes the movement barrier. Both crossings emit explosion
type 0, particle burst 15 and a sound from 98–103. The native target
list stores these objects after defense goals and turrets so neither
the objective count nor gun targeting includes ordinary crates.

QA 302 injected moving projectiles in Tomb, Chinese, Village and Docks
at 38 placements. In 152 observations all damage values through 1
retained the intact solid, values above 1 through 2 retained the
damaged solid and values above 2 left nonsolid debris. Not every
projectile reached its intended target. The four rounds ended with
9, 8, 12 and 3 broken objects respectively. These are controlled
projectile checks, not player aiming tests.

QA 303–305 used a temporary camera to inspect both transitions.
Tomb and Chinese showed splintered sides followed by low debris.
The initial Village view was inside another cask. A side view showed
the full cask, lit burst, smoke, broken staves and collapsed remains.
Player-sized movement sweeps in all three missions stopped at the same
point before and after the first hit threshold, then passed through
the former obstacle after the second. This tests collision directly,
without physical input. Model 288 was absent from the installed maps.
Audio timing and exact particle matching remain unverified. All four
tests used isolated saves, cleaned up and returned to debug XShell.

### Xbox QA 299–301, Story groups, awards and intact crates

QA 299 started with no player bank. A newly created profile cleared
all nine solo Easy missions in sequence. Test code supplied positions
only for pickup and delivery checks. Every level recorded one delivery
and one accepted update. The number of available Arcade levels grew from 3 to 6
to 9, and the final mission opened Challenge (mask
0x49). QA 300 reloaded generation 19 and reported all nine matching
Easy times and no Normal or Hard times. This verifies progression
under assisted conditions. It leaves routes, co-op and difficulty
variants open. Opening gameplay captures were inspected on all nine.

QA 300 used four profiles for a 4,006-tick Deathmatch ended from
pause. The Xbox Awards page showed None for A and AA, Most Outgunned
for AAA, and Most Cowardly, Sloth and Underequipped for AAAA. All
four accepted updates succeeded. QA 301 loaded generation 27 and
confirmed one Arcade game per profile with matching earned masks
(0/0, 0/0, 0x20000000/0 and 0x08200000/0x20). Other award criteria
were not exhaustively exercised.

The Docks start in QA 299 showed diagonal cuts across intact crates.
The disc models for crates 2–6 have empty roots and alternate children.
The original damage routine switches bits 2, 4 and 8 in sequence.
Build 301 selects child 1 at placement instead of drawing the broken
shells over it. QA 301 confirmed continuous panels from the same
Docks viewpoint. This fixes the intact appearance. Damage transitions
and collision changes on destruction remain open. All three runs used
isolated saves and returned to debug XShell by warm reboot.

### Build 298, Story results and mission selection

QA 297 showed Mission Complete on an unplayed Chinese after Tomb.
Changing missions, difficulty, challenge or game type now dismisses a
previous result without discarding storage warnings. A blocked horizontal
move keeps the result. Only mission changes were checked visually here.

On Xbox, a temporary profile retained both Challenge wins from QA 296.
QA 297 delivered the Tomb objective and saved generation 5. On fresh
launch QA 298 displayed the saved Tomb time, then completed Chinese
and Cyberden on Easy with one delivery each. Both updates succeeded
(generations 7 and 9). Captures showed Mission Complete on each finished
mission and no stale notice on the next one. Village became selectable
on Easy with Normal and Hard dimmed.

Test builds temporarily supplied player positions during pickup collision
checks. The ordinary item, scoring, reward and sign-on code handled each
delivery. The test did not traverse the missions or verify enemy placement,
co-op, higher difficulties or physical input. QA files were removed after
warm reboots to debug XShell.

### Xbox QA 295–296, Challenge progression on build 294

Two launches used disposable sign-on files and process-local input. The
starting profile already had Challenge mode open. Test code supplied head
hits directly to the damage routine on active enemies. The game handled
detachment, respawning, counters, scoring, results, rewards and saving.
This bypasses aiming, reach and weapon contact. These times are test data.

* 1-A showed 5/50 during play, completed in 4,140 ticks (1m 9.0s) and
  displayed New Best Score. Bot set and bot notices logged. The update
  prompt accepted the save to generation 2. The test script entered
  character selection again and reported failure on its own timeout.
* After a warm reboot, both banks validated. The briefing showed the
  saved 1-A time and Right opened 1-B. The second script stopped sending
  confirmation on return. 1-B completed in 2,385 ticks (39.7s displayed).
  Captures show New Best Score, New Playable Character available and
  the unlocked 1-C briefing after the generation 3 save.

This covers two Challenge wins and one cross-launch reload. It does not
establish every reward, multiplayer medals or unassisted completion.
Both launches returned to debug XShell by warm reboot.

### Build 294, armed pursuit distances

The original attack routine reads two distances from each of the 26
records at 0x380920. Previously a mobile Story gunner could keep
closing until two metres from the player. Ordinary armed pursuit now
brakes below the midpoint (0x2c1dc0), handles height separation above
1.5 and resumes navigation on lost sight or beyond the outer distance
plus one (0x2c20e4). The same table retains the cover burst counts.
This covers the approach and holding rules. Close-range evasions,
lateral steps and matching every attack phase remain open.

Both Xbox builds compiled. Offline checks matched every distance and
burst to the supplied data. The Xbox ran recordings 1, 2 and 5 with
the title wait shortened. Nine inspected frames show the industrial
corridors and shots, Tomb exterior, interior passage and final crate
room, plus Arcade rank and the R108 kill message. No health override.

| Recording | Stops | Lost sight | Beyond range | Result |
|---|---:|---:|---:|---|
| 1 | 9 | 7 | 0 | Player lost at 1,670 of 3,612 ticks |
| 2 | 12 | 9 | 1 | All 3,619 ticks, 35 hits and 0.831 pre-armour damage |
| 5 | 9 | 0 | 0 | Dismissed at 1,068 with simulated A on port four alone |

The dismissal now reports consumed ticks correctly. The Xbox returned
to XShell by warm reboot. Tomb still needed 3,079 random corrections,
so full duration does not establish route fidelity. The first recording
still shows the player firing into nearby walls. Recordings 3, 4, 6 and
7 have not run with this change.

### Build 293, title recording setup and dismissal

gameReset at 0x21ebb4 clears radar and sets the playback flag. Neither
of the recorded modes adds teams at 0x21ed3c. playerRestart at 0x27f938
reads the solo character at byte 21. Both byte 18 and byte 21 happen
to be zero in all seven supplied headers. The changed conversion
therefore produces identical files. Use the recorded player even for
Story playback. Normal Story selection retains its mission cast check.

QA 292 shortened the title wait and played all seven in order on Xbox.
Both Arcade recordings ran 3,605 ticks. The five Story recordings lost
their player at 1,562, 1,779, 1,493, 1,189 and 2,490 ticks respectively.
The eighth start wrapped to the first recording. Port four's A button
did not interrupt it with port one connected.

QA 293 checked the new setup on all seven. Inspected tick 120 of each,
the first Story camera at 630 and 1,140, and the returning title.
Both Arcade scenes show DEMO and rank without radar. The first Story
death still occurred at tick 1,562. It faces a wall at 630 and returns
to the corridor by 1,140. All other clips were intentionally interrupted
by A with port four alone. Each reported exitPorts=8. The summary used
the empty dismissal frame and reported zero ticks. It now reads the
session clock. This last logging change passed the Xbox builds and offline
checks but awaits hardware confirmation. Both tests ended in XShell.

Route drift and early deaths remain unresolved. Neither a complete
playback duration nor random state correction establishes route accuracy.

### QA 291, all weapons on build 290

A four-seat Xbox fixture made all 32 choices available, supplied reserves
and extra health, and selected a new group of four every 360 controller
polls. Normal draw, trigger, reload and discharge code handled the inputs.
All 643 recorded kick impulses matched the original action records at
0x366218, scaled to ten-thousandths. Both hands fired in both modes of
all eight pairs. All 356 consecutive within-burst intervals matched the
original per-hand repeat and half-primary delay, including the extra tick
when the right hand checks the left before its update. All 70 reloads
and cycles finished in 42 ticks, 40 for the rocket launcher or 69 for
break actions. The remote mine secondary triggered three detonations.

Reviewed 16 four-view frames. They show paired models, spent cases,
a revolver flash that clears, lowered weapons, a brick in flight and
an explosion by the mines. The captures do not resolve every effect,
continuous recoil motion, dry-fire edge cases or physical vibration.
The test paused and returned to the debug shell via warm reboot.
It made no change to the installed player executable.

### Build 290 saved Duplex and default MapMaker music

A zero music selection is Default. The old path passed zero to the
level header and skipped playback. lvGetTuneNum at 0x225988 returns
an explicit selection unchanged. Otherwise its table at 0x3a0da0
selects tracks 3, 2, 1, 5 and 4 for Virtual, Industrial, Gothic,
Alien and Spaceport respectively. Checked all five against the supplied
executable and catalog. Resolve the default only in the assembled map
so changing the tile set still changes the default. The installer now
checks the presence of all selectable tracks and the five defaults.

A fresh 480p Xbox process used isolated copies of both recovered saves
and the profile from build 289, with process-local controller input.
The browser loaded generation two from slot one. The saved and template
maps share the name Duplex, so the selected index and generation were
checked in both the browser and assembled level. The selector showed
Deathmatch and Capture the Bag. The host confirmed Deathmatch after
setup and character selection. Level 100 loaded eight rooms, 14 starts
and 16 objects. The saved Default setting resolved to Industrial.
The music stream retired 59 packets without starvation. Track selection
and streaming were observed independently of the user's prior audio check.

Captures showed the map layout, arena selector, lit rooms with bots,
weapon pickups, HUD, dimmed pause view and later damage during play.
Pause resumed. Four flashes were submitted and ammo changed from ten
to six. These snapshots do not establish every recoil phase or the
other modes. A simulated reset chord exited from pause. XShell and
XBDM returned after warm reboot. Both map files were byte-identical
to their inputs before the isolated test files were removed.

### Build 289 MapMaker save recovery

MapMaker now uses the same write-through, flush, close and byte comparison
as profile and campaign saves. The existing variable-length map format
is unchanged. It also reopens the layout through the map reader and
checks generation and digest before clearing the unsaved indicator.
Save prompts distinguish unavailable slots from empty ones. An occupancy
or generation change between browsing and saving prevents the write.

A 480p Xbox run used process-local inputs through sign-on, Arcade,
MapMaker and the editor. Test files were isolated on F. A three-byte
invalid record in slot two remained unchanged after a save attempt.
The menu displayed Unavailable. Saving Duplex in slot one produced
generation one with tune 0. The settings screen showed Gothic after
changing the music. The overwrite prompt appeared and the browser
reloaded generation two with tune 1.

The test then truncated only the new isolated copy to three bytes.
Browsing away and back recovered generation one with tune 0. Another
confirmed save and reload gave generation two with tune 0. Both files
read back after the warm reboot were 368 bytes with valid checksums
and identical payloads including four tiles and 30 items. The captured
browser views matched before and after resaving. A simulated reset chord
exited MapMaker. XShell and XBDM were present after warm reboot.
Removed the test files after readback. This covers same-session recovery
and durable bytes. A fresh player launch reading the recovered map,
physical reset input and real storage faults remain unverified.

### Build 288 column opacity and two-player spawn evidence

planetspawnPropTick multiplies vertex opacity by 127 and calls fptoui
at 0x27baf8. The unpacker stores the sign at offset 4 (0x2e3b84 and
0x2e3b98). For a set sign, 0x2e4540 branches to the return with zero
in the result register. The native signed conversion followed by a byte
mask wrapped negative values into bright alpha values. Clamp the negative
wave to zero while retaining the positive peak of 139. This matters at
both ends of the delayed bottom wave.

The 480p Xbox verification build selected a column and a sphere for
the two local arrivals in Tomb. It used isolated profiles, controller
samples and the regular Arcade setup. Only the verification build
overrode the two initial style choices. All 104 negative bottom samples
had zero packed alpha. Three planet groups produced 30 sprites. The six
gameplay captures at ticks 22, 47, 74, 106, 141 and 161 show scattered
white particles, a bright yellow column, then a fading column and a
clear upper view. The lower view shows blue arcs and a diffuse blue
glow that diminishes by tick 161. These samples do not establish exact
occlusion, random style selection or the last sphere particle tick.

The QA launch label still expected the four-seat script's frame 345.
The two-seat log shows the guest cancelling on the first host Start,
both players ready again, then a new host Start at frame 1416 (script
step 291). The simulated disconnect affected unused port four. Both
the Back and Ready captures match the two active seats. This run
cannot verify an active-seat disconnect. Warm reboot restored the
debug shell. Removed the test files and left the ordinary XBE untouched.

### Build 287 arrival visibility and shutter sequence

The spawn capture previously accepted a projected center after the shader
had truncated its alpha to zero. The native arrival definition now supplies
whole alpha units to both the capture filter and the draw, with compile-time
checks at the overlapping ramps and the tail of the ring effect.

One 480p Xbox session followed the four-seat Arcade setup into Tomb with
process-local controller samples and isolated saves. The verification XBE
recorded two vertical lines across player two's stage for 16 consecutive
menu submissions. The line at x=360 was black before and at selection.
The next four submissions had exposed strips 127, 67, 105 and 143 pixels
high between red panels. The following ten had no panels. The character
line at x=480 retained detail. Both full Ready captures show all four
characters, the host Start Game prompt and three waiting prompts. A
simultaneous cancellation did not launch the match. The later deliberate
host press did. The paused view shows the host pause tab and three waiting
views over the matching dimmed gameplay backgrounds.

The test kept the sticks still after backing up and delayed firing and
pause. Six 192 by 144 RGB565 regions from seat three show yellow stars
and bands at ages 18 and 42, a narrow band at 89, residual glow without
the band at 90 and no distinct star or band at 105 and 108. The last two
samples cannot resolve an alpha of one against a textured surface.
These observations cover one ring arrival and the sampled shutter cycle.
The capture fence and variable menu update intervals preclude an exact
comparison of transition duration. Other arrival styles remain open.
The console returned to the debug shell by warm reboot. Removed the
isolated test files and left the ordinary build 286 installed.

### Character shutter and spawn comparison through build 290

The supplied executable stores 4.8 and 1/60 at 0x3ac9dc and 0x3ac9e0.
At 0x238ce8..0x238d40 the original folds twice the elapsed phase around
one, then multiplies by 127 for the flash and half the seat height for
the bars. The two fills at 0x238d70 and 0x238da4 use red 127 with
blending disabled. The native curve reaches 0.96 at tick 6, 0.88 at
tick 7, 0.72 at tick 8 and clears at tick 13. A narrow exposed strip at
the closest sampled approach is expected.

For 13 Xbox capture pairs from builds 280 through 286, read the upper
half of the raw RGB565 buffer at x = 9 times width / 16, clear of the
model and labels. All shutter samples have two 0x7800 runs separated by
a brighter strip. All matching all-ready samples are black at that column.
Build 286 at 480p gave 104 red rows, 28 flashed rows and 107 red rows,
then a black divider. At 720p the counts were 128, 100 and 131 plus the
divider. These fit the tick 7 and 8 openings to within one raster row.
The captures lack the precise input timestamp, so the inferred phases
do not independently verify onset or the full close and reopen sequence.

The original manual particle table starts at 0x3698c0 with 104 bytes per
group. Offsets 12, 24 and 28 give lifetime, rise and fall in seconds.
The rise branch at 0x2a08b0 takes precedence even when the intervals
overlap. The factor of 40 at 0x2a0a30 is applied before integer conversion
at 0x2a0b10. The native arrival table and particle shader agree at the
following nominal 60 Hz boundaries.

| Group | Lifetime in ticks | Rise | Fall | Last tick with nonzero integer alpha |
|---|---:|---:|---:|---:|
| 9 planet | 138 | 3 | 102 | 135 |
| 10 sphere | 210 | 24 | 180 | 205 |
| 11 ring glow and 12 star | 108 | 24 | 90 | 105 |
| 16 pickup | 210 | 24 | 180 | 205 |

For both ring groups, alpha goes from 38 at age 23 to 37 at age 24
because the fall is already underway. At age 90 the ring mesh ends
while the sprites still have alpha 8. At age 105 alpha is 1 and at 106
it is zero. Group lifetime includes two fully transparent ticks.
Build 286 captured the star at age 18 and the same screen region 24 ticks
later at both resolutions. The stars moved and the red ring remained
visible. These images do not show the terminal fade. Compare that phase
in a stationary view, accounting for occlusion and the camera position.

### Build 286 projectile emission clocks

bulletTick requests rates of 60, 20, 10 and 80 per second at 0x28b300,
0x28b8ac, 0x28be40 and 0x28bee8. particleNewTrail calls the player-count
scaler at 0x2982dc. particleTrailTick counts whole intervals from the
last sample and resets that timestamp when writing (0x29af3c through
0x29af74 and 0x29b00c). The native emitter uses integer 60 Hz ticks.
For three or four seats the TNT smoke rate is 10 divided by four and
truncated to two, giving 30 ticks between samples. The old delay was 24.
At two seats a 40/s spark source needs two ticks from its last write.
Compile-time checks cover these rates and rocket intervals.

A 42-tick ember fade no longer triggers another group. Keep sampling
until the source stops or the group fills. Skip the invisible portion
in shared draw preparation. Integer ticks can differ from the original
accumulated floating-point seconds at interval boundaries.

The diagnostic projection estimates rectangular bounds for rotating
trails and clipped area for axis-aligned explosions before depth and
texture tests. Overlapping areas count separately. The 720p peak frame
had 10,403,846 pixels of trail bounds and 204,658 explosion pixels.
These figures cannot measure GPU work or establish a cause for the
previous rocket misses.

The Xbox test selected TNT (choice 21) through the Arcade editor with
process-local inputs on four seats, Tomb and six bots. Each run covered
1,755 distinct displayed gameplay intervals in two segments.

| Output | FPS | Average ms | Worst ms | Over 33.333 ms | Throws | Bursts | Embers |
|---|---:|---:|---:|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.708 | 0 | 83 | 75 | 2,697 |
| 720p | 59.940 | 16.683 | 16.705 | 0 | 80 | 76 | 2,650 |

Both captures show lit fuses in all four views and moving spawn stars
in the paired crops. They do not establish the entire airborne trail or
every fuse animation. The build 285 rocket workload remains open at
720p. The ordinary XBE was installed and verified by readback only.

### Builds 284 and 285 rotated particles and command capacity

The native particle shader projects the padded viewport onto each rotated
sprite axis. Clipping position and UV at the same local coordinate keeps
the visible texels in place. Checked both signed projections across 2,048
angles offline. The 116 instructions overlap the room slot. Restore the
active room program after effects. The fixed and variable light packets
use 539 and 597 words respectively, including the fixed-light slot skip.

The original specialfxCreate assigns paired groups 11 and 12 at 0x2aa2b0
and 0x2aa750. specialfxRingSpawnTick rotates them in opposite directions.
The group records at 0x3698c0 + 104 times the group select glow_004b and
star respectively. The old capture always selected the glow first.
Build 284 required every star tip inside the viewport and found no sample.
Build 285 requires the core inside the view. Both sets of Xbox crops at
ticks 19 and 43 show a four-point star at the logged center followed by
a change in position or coverage. This verifies visible stars at both
resolutions. Full fade timing and original appearance remain open.

Four-seat Tomb with six bots and rockets, process-local inputs, 1,755
displayed gameplay intervals per run across two segments.

| Build | Output | FPS | Average ms | Worst ms | Over 33.333 ms | Ring waits |
|---|---|---:|---:|---:|---:|---:|
| 284 | 720p | 57.202 | 17.482 | 33.376 | 84 | 514 |
| 285 | 720p | 59.298 | 16.864 | 33.377 | 19 | 0 |
| 285 | 480p | 59.940 | 16.683 | 16.720 | 0 | 0 |

The 512 KiB command ring stalled 13.550 ms on frame 2074 of build 284.
Build 285 reserves 1 MiB for expanded methods across three targets with
37,596 KiB free at 720p match entry. Workloads varied across runs.
The 720p floor still failed. Worst frame 1952 used 61,931 linear words,
47 smoke and 82 explosion quads, with a 20.451 ms ready interval.
Only 430 estimated ring and star pixels fell inside the views that frame.
Those estimates include overlapping areas before texture and depth tests.
The ordinary build 285 was installed and read back without launching it.

### Build 283 viewport clipping for explosions

A separate NV2A program clips each edge of an explosion to the current
camera with a rounding margin. It adjusts UVs by the same fraction.
Rotated particles keep uniform scaling. All cameras share one upload
per active program and retain their own blend order. Both programs fit
before the resident room shader. Checked 2,240 UV samples offline.

Both Xbox runs followed the four-seat Arcade menu path with process-local
input, six bots and rockets on Tomb. Each recorded 1,757 distinct frames
in two gameplay segments, yielding 1,755 intervals.

| Output | FPS | Average ms | Worst ms | Intervals over 33.333 ms |
|---|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.708 | 0 |
| 720p | 59.872 | 16.702 | 33.367 | 2 |

720p still failed the floor. Frame 1398 had zero smoke or explosion
quads and a 16.924 ms ready interval. Frame 1658 had 55 smoke and 54
explosion quads with a 19.176 ms ready interval. Match workloads vary.
The change from 29 misses to two cannot be attributed solely to clipping.

At both resolutions the upper right shutter surrounded a bright strip
with dark red panels, then all four models were visible. Explosions
appeared in every seat. The two spawn crops at ticks 19 and 43 show
moving red bands. At 480p a blue effect surrounds a nearby character.
The 720p crops do not resolve the stars. Exact timing and original
visual parity remain open. The ordinary XBE was installed and read back
without launch. Both tests returned to the debug shell by warm reboot.

### Builds 281 and 282 particle projection and shader constants

The original particleTrailGfx (0x29f904..0x29f920), particleBurstGfx
(0x2a00d8..0x2a00fc) and particleStreamGfx (0x2a0548..0x2a0568)
divide radius by normalized Z. Keep the signs and axial UV corners
of particleRender. Arrivals and impact clouds use signed clip Z.
The vent stream uses the original maximum opacity of 40.

Build 203 looked up the first texture record 16 bytes too early.
The stream texture table starts at 0x369810 (0x2a0338). Group 20
uses explo_02b and group 21 uses glow_128. They are already in the
installed pack. The converter checks the original indices and names
and installation checks texture dimensions. Offline verification
rejected each shifted index and accepted the original records.

Build 281 submitted trails at both resolutions but the captures did
not establish visible particles. Its compiled shader required zero
and two in c[93]. That register holds room lighting and the compiler
emits the initializer as a comment. A wrong sign comparison or clipping
scale can collapse the sprite. Build 282 uses the explicitly uploaded
zero and half in c[34] across particles, gun sparks, streaks and pulses.
The build rejects implicit Cg constants. All 12 shaders passed in both
build variants. The same check detected the older particle program.

Build 282 used process-local input through the Arcade menus to select
rocket launchers for four players with six bots on level 26. Each run
displayed 1,757 gameplay frames across two segments with 1,755 intervals.
The 480p capture shows the blue spawn ring and star sprites on seat two
at ticks 19 and 43. The 720p crops do not resolve the stars. Both full
gameplay frames show explosions in every view. No claim of exact trail
appearance or fade timing. Neither run exercised vent smoke, destroyed
gun smoke, debris or the two charge streams.

| Output | FPS | Average ms | Worst ms | Intervals over 33.333 ms |
|---|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.715 | 0 |
| 720p | 58.966 | 16.959 | 33.368 | 29 |

The 720p run failed the floor. Frame 1554 submitted 36 smoke and 53
explosion quads. Preparation took 1.162 ms, drawing 4.880 ms and
submission to ready 28.000 ms. The preceding ready interval was
19.345 ms. These overlapping readings do not isolate GPU work per effect.
Earlier performance with collapsed sprites cannot establish fidelity or
performance of the corrected renderer.

### Build 280 four-player spawn and shutter checks

The CPU coverage estimate in build 279 repeated particle projection per
camera in ordinary play. Only explicit diagnostics now request it. The
native shader and shared sprite commands are unchanged.

For an arrival check, place capture.spawn alongside the ordinary XBE.
It takes precedence over capture.flash for that match. The first eligible star,
planet or sphere with a projected core inside its viewport, horizontal
radius of 8 to 144 pixels, an unobstructed collision ray and age of at
least 18 ticks selects a
192 by 144 crop. The next capture uses the same rectangle at least 24
simulation ticks later. Both reuse the muzzle buffers and are saved
after gameplay as two consecutive RGB565 images in spawn.565. Check
the current Timesplitters.log spawnCapture record for saved=1 before
using that file. A projected center alone cannot establish visibility.

The Xbox tests used four process-local controllers and six bots on
level 26. They exercised character selection, disconnect and reconnect,
team assignment, host confirmation, movement, fire, aiming and pause
with isolated save data. No physical controller verification is implied.
At 720p the upper right shutter narrowed to a flashed strip between red
panels. All four models returned. The match displayed 1,800 distinct
frames at 59.940 FPS, averaging 16.683 ms with a 16.704 ms worst interval
and zero floor violations. The initial capture picked a wall. The QA
wrapper reported failure after pause because it expected the results
page. The 480p fixture checks for the requested paused exit instead and
uses the nearby particle and collision tests described above.

At 480p the same shutter closed and all four characters returned.
The run also reached pause with 1,800 distinct frames averaging 16.683 ms
at 59.940 FPS, worst 16.704 ms, zero floor violations. No nearby
particle qualified while running forward. The final 720p run backed
away from the spawn, then resumed combat. Seat one showed the red
ring crossing the lower part of the view at ticks 19 and 43, partially
obscured by an actor and weapon. Both copies took under 1.2 ms each.
The pause exit passed. All 1,799 intervals averaged 16.683 ms at
59.940 FPS with a 16.715 ms maximum and zero floor violations.
These captures do not resolve individual spark shapes or establish
sphere, blast or column fidelity. Three and four players select the
ring, so verify the other styles with fewer players.

### Build 279 spawn particles and character shutter

The original fxSelectCharGfx passes 0x7f000000 at 0x238d70 and 0x238da4.
dlFillRectangle takes red from the high byte at 0x2b84b4. Draw both
opaque panels in dark red and truncate each edge separately in menu
coordinates. Xbox captures show dark red panels during selection and the full
character visible after cancellation at 480p and 720p. Four-player
shutter timing remains unchecked.

particleManualGfx at 0x2a0ad0..0x2a0d40 puts the four texture corners
on the rotated axes. The old arrival sprites covered twice the intended
unclipped area. The native shader now uses the original UV order for
arrival and pickup sprites. Extreme projections shrink positions and
UVs together outside the visible region. Local checks covered four
corners at all 2,048 angles. Check the actual effect during spawning,
including the fade and depth ordering, before accepting the change.

Build 278 measured 599 distinct frames on Xbox in single-player Challenge
1-A at 720p. The average was 16.767 ms (59.641 FPS), with three intervals
at 33.367 ms over the floor budget. Frame 753 had an estimated 3,686,400
overlapping sphere pixels versus 8,877 pixels of impact bounds. This
estimate counted clipped rectangles before depth and texture tests.
Build 279 counts clipped diamonds for spheres. Neither estimate measures
GPU time. Build 279 followed the same single-player Challenge path with
process-local input and a pause for capture. Each mode displayed 553
distinct gameplay frames across two segments with 551 intervals at
59.940 FPS, averaging 16.683 ms with zero intervals over 33.333 ms.
Worst intervals were 16.702 ms at 480p and 16.726 ms at 720p. The
480p run submitted sphere particles and the 720p run submitted rings.
Neither tick-91 still showed the burst. Verify its appearance with
event-triggered captures and check 720p sphere performance separately.
These samples do not establish four-player performance.

### Build 277 Challenge rewards and menu verification

weaponsetAvail at 0x232dd4 and the five chrAvail branches starting at
0x224c78 call unlockedEx. Challenge rewards use the combined nonzero
score at 0x57c. The Brick preset, custom weapon list, reward notice and
bonus bots now follow that rule. Win counts remain separate. Compile
checks cover all 27 slots and zero, negative and positive scores.

Two stock Xbox runs used isolated synthetic profiles and process-local
controller samples. Both profiles contained a solo clear of level 27
and six wins. With zero scores for 2-A and 4-C at 720p, the log showed
bonusBots=1e, brick=0 and challengesOpen=4820c9. With positive scores
at 480p it showed 1f, 1 and 4820d9. These deliberately constructed
records exercise eligibility on load. They do not establish that those
zero scores can be earned or verify a full campaign or reward save.

Inspected the fixed Harry Tipper preview and 1-A Mansion gameplay at
both sizes. At 480p the 1-A and 2-A briefings, 100 Kills best score,
Ready, cancellation, timer, heads counter and pause were visible. Both
runs required a fresh launch press and exited from pause through the
simulated reset chord. Physical input and challenge completion remain open.

Each run produced 599 distinct frames and 598 intervals. At 480p the
average was 16.683 ms (59.940 FPS), worst 16.699 ms with no misses.
At 720p the average was 17.046 ms (58.665 FPS), worst 33.368 ms.
Thirteen intervals exceeded 33.333 ms. The eight recorded miss details
span frames 736 to 761 with five smoke quads each. Submission to ready
reached 37.802 ms on frame 747. The counters do not isolate the GPU
cost of individual passes. The 720p floor remains unmet.

### Build 276 Story and Challenge character screens

Story uses the selector at 0x354ca8 with prompt 127 and the same row
offsets as Arcade (0x23b9a0). Challenge uses 0x353d88 with prompt 184
and row 170 (0x23c58c). Both draw the name under the preview. Story
enables arrows at 0x23b600 and Challenge disables them at 0x23c39c.
Removed the separate side layout, profile and mission labels, fraction
and text arrows. Ready uses the shared waiting and host prompts.
The characterPage diagnostic records the mode, seat and choice counts
and whether the preview loaded.

Each stock Xbox run combined isolated sign-on, solo Story selection,
switching from Captain Ash to Lady Jayne, Ready, cancellation, another
Ready and a fresh launch press. Inspected the centered selector, Ready,
return to Lady Jayne, Tomb gameplay and consecutive flash and clear
captures at both resolutions. Also inspected sign-on, loading and pause
at 480p. Process-local controller samples triggered reset from pause.
The test intercepted the final dashboard call and returned via XBDM warm
reboot. Physical input, co-op framing, exact preview animation and
Challenge visuals remain open. Challenge was locked on the test profile.

Each short solo sample had 599 distinct displayed frames and 598
intervals at 59.940 FPS, averaging 16.683 ms. Worst intervals were
16.709 ms at 480p and 16.697 ms at 720p. No refresh was missed and
no interval exceeded 33.333 ms. Longer sessions remain unverified.

### Build 275 pause control save recovery

An accepted pause edit previously lost its retry tracking when a write
failed. Closing the page also discarded its warning. Accepted edits now
share one pending profile bank across seats. The warning survives page
closure until a successful write. Pause entry, paused edits, resume and
match exit provide retry opportunities outside live gameplay. The
controlsSave log records affected seats, prior failures and success.

At both resolutions the stock Xbox test used process-local controller
samples and isolated profiles. An exclusive lock blocked the first write
after Player 1 changed inversion. The captured Setup page showed Changes
unsaved. After release the match exit retry succeeded before result
approval. All four approvals succeeded in order. Both archived copies
passed checksums at each resolution. Against build 274 only Player 1
inversion differed in the 16 control records. Inspected the return to
Select Level and consecutive flash and cleared frames in both runs.
Resume and reset during a failed write, repeated failures and physical
controller input remain unverified.

Four-player Tomb Deathmatch displayed 1,800 distinct frames per run
over 1,799 intervals at 59.940 FPS, averaging 16.683 ms. Worst intervals
were 16.706 ms at 480p and 16.708 ms at 720p. Neither run missed a
refresh or exceeded 33.333 ms.

### Build 274 stick center and reset routing

The linked Xbox SDL driver complements the two signed Y samples. A
centered stick can therefore read as -1. The old conversion rounded
that to -1/128 before vertical inversion. Manual aim used that offset
without a dead zone. Round each half independently to preserve zero,
the signed endpoints and the original joyFixVal divisors at 0x2030a8
and 0x2030c4. Compiler checks cover the 256 sample representatives.
An independent integer check covered monotonicity and range for all
65,536 input codes. The driver maps Black to button 5 and White to 4.
The reset log records the port and mask before profile remapping.

On stock Xbox both four-player Tomb runs used game-local input. At
Select Level after results the test supplied triggers on port 1 and
Back plus Black on port 4 to the button decoder. Both rejected the
split chord. The complete port 4 chord produced mask 0x8e0 and exited
the title. The test intercepted dashboard launch and the host issued
a warm reboot into the debug shell. Physical input, vibration, the
other reset entry points and dashboard arrival remain unverified.

Inspected both four-view scenes, flash and recovery pairs and returns
to Select Level. All four isolated saves passed in each run. Each
displayed 1,800 distinct frames over 1,799 intervals averaging 16.683 ms
(59.940 FPS), with zero misses or floor violations. Worst intervals
were 16.710 ms at 480p and 16.723 ms at 720p.

### Build 273 Xbox save directory and settings retry

Profile and settings writers now close, reopen and verify the exact
length and every byte before advancing to the next slot. A settings
scan error previously disabled saving for the entire session. Rescan
on the next write and preserve pending edits. Refuse newer generations
and divergent records at the same generation. Compare checksums after
migration so a legacy format has a consistent baseline.

The stock Xbox tests used process-local pads and unique filenames in
the normal E drive UDATA directory for title 54530001. The 720p run
checked those names were unused and created four profiles. After warm
reboot the 480p run matched all three files byte for byte against the
archived copies and loaded generation 9. The Sign On capture showed
A, AA, AAA and AAAA selected in order. An exclusive lock caused a
settings scan error. After release, the next save rescanned successfully
and wrote generation 2 with the original settings payload intact.

Both runs showed four-player Chinese Deathmatch, the Save Sign On prompt
and the return to Select Level. Every player approved the results twice.
Generation 14 held two matches and 3,600 ticks for each player. In both
runs the final approval changed only Player 4 data, generation and
checksum. All archived checksums passed. The game removed the isolated
E files. The user's existing files and original failure remain unverified.

Each run displayed 1,800 distinct frames and 1,799 intervals averaging
16.683 ms (59.940 FPS). Worst intervals were 16.709 ms at 720p and
16.730 ms at 480p. Neither missed a refresh or exceeded 33.333 ms.

### Build 272 overlap target clearing with simulation

After controller sampling and pause decisions, submit the level clear
when the next buffer is free. A busy target defers acquisition until
drawing. Check ownership again and require matching target, screen
shift, lighting and color before using the clear. Draining cancels it.
The early command submission cost falls within simulation timing.
Lead measures time from issuing the clear until the ordinary draw
entry point. It does not measure GPU duration or time saved.

Both stock Xbox runs used process-local input for four-player Chinese
Deathmatch with paired pistols. Each recorded 1,800 updates, 1,800
level ticks and 1,800 distinct displayed frames. All 1,799 intervals
per run met one refresh with no skipped or lost frames.

| Mode | FPS | Mean ms | Worst ms | Over 33.333 ms | Early clears | Mean lead ms |
|---|---:|---:|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.706 | 0 | 1,800 | 1.769 |
| 720p | 59.940 | 16.683 | 16.708 | 0 | 1,800 | 1.843 |

Inspected both four-view captures, successive flash and recovery images,
the host pause and three waiting overlays with the scene underneath,
and the return to Select Level. Four approvals and both isolated save
checksums passed per run. No missed cues, starvation or audio errors
were reported. These runs never encountered a busy target during early
acquisition. They do not establish controller latency, reproduce the
earlier dark strip at the same position or cover sustained heavier
workloads and other modes.

### Build 271 doorway visibility at the eye plane

An opening spanning the eye plane previously inherited the entire parent
window. For each camera that actually reaches such an opening, project
the front vertices and test each proposed edge against the vertices
behind the eye in homogeneous coordinates. Relax an edge to the viewport
when its inequality cannot be established. Descendants share the resulting
window. The ordinary front-facing projection and room order are unchanged.

An offline geometry check used 132 installed room graphs and 5,166
eye-plane crossings. All 41,800 vertex-axis checks satisfied the retained
half spaces. The stock Xbox exercised four-seat Chinese Deathmatch with
process-local pads. Each run displayed 1,800 distinct frames over 1,799
intervals. Visibility totals also include paused views and repeated uses.

| Mode | FPS | Mean ms | Worst ms | Over 33.333 ms | Narrowed uses | Rejected uses |
|---|---:|---:|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.704 | 0 | 4,575 | 13,353 |
| 720p | 59.907 | 16.693 | 33.366 | 1 | 3,104 | 8,436 |

Frame 2257 at 720p had a 17.249 ms submission interval, 17.151 ms
ready interval and 0.173 ms of prior margin. The two runs exercised
different views. Neither establishes a fixed timing gain or sustained
floor compliance. Inspected both four-player views and flash recovery
pairs, plus the 480p return to Select Level. A dark strip at the left
of the second 720p viewport contains varying shades and still needs
comparison at that camera position. Continuous doorway transitions
remain unverified. Both runs saved all four isolated results and both
generations per run passed independent checksum checks.

### Build 270 first-person depth coverage

Partition each resident weapon into body and flash bounds once at load.
Project the flash box only on its visible pose. Include translated slides,
pivots and shells in the shared clear before drawing either hand. Clip
boxes against a conservative near plane and include edge intersections.
Mixed weapon swaps retain a full viewport clear. The installed catalog
check covered 32 choices with 25 separate flash parts. A numerical
check sampled 183,367 projected coordinates across 3,000 transforms
including 1,850 crossing the guard plane.

On the stock Xbox both four-seat Chinese Deathmatch runs used in-process
pads and displayed 1,800 distinct frames over 1,799 intervals each.
Inspected the four views, paired pistols, impact marks and successive
flash and recovery captures at both resolutions. All four approvals
succeeded in each run and both generations passed checksums. Inspected
the return to Select Level at 480p. Neither run exercised near clipping,
rotating parts or shotgun shells. Those still need visual verification.

| Mode | FPS | Mean ms | Worst ms | Over 33.333 ms | Partial clears | Pixels cleared |
|---|---:|---:|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.706 | 0 | 8,867 | 150,394,224 |
| 720p | 59.412 | 16.832 | 33.370 | 16 | 8,809 | 340,794,896 |

The 720p weapon clears averaged 38,687 pixels per view including pauses,
down from about 206,106 in build 269. The floor failed. Opaque and
translucent room passes averaged 13.610 and 15.248 per frame compared
with 7.044 and 6.093 previously. Frame 1931 had an 18.533 ms ready
interval after 0.927 ms of margin. These workloads cannot isolate the
timing effect of the smaller clears.

### Build 269 retry after interrupted profile access

Previously a failed storage scan left every save attempt disabled until
reload. A blocked write now tries to mount the drive if necessary and
rescans both files without loading over staged results. A newer generation
or a different checksum at the same generation blocks the retry. The
saveError record distinguishes open, short transfer, write, flush and
close failures in the profile and settings writers.

The 720p stock Xbox test used process-local pads and isolated files.
With generation 8 committed, the test held the sibling open exclusively
and forced a rescan on Player 4 approval. The scan reported one valid
file and an I/O error. Inspected the Save failed screen for AAAA.
After release, A Retry found both files valid and committed generation 9.
Inspected the return to Select Level. Both file checksums passed. Only
the generation, checksum and Player 4 history and visit bytes changed.
Each player had one match and 1,800 ticks. This verifies recovery from
a transient read error. Ordinary E drive files, conflicts, remounts and
the original failure cause remain unverified.

Chinese four-player Deathmatch showed 1,800 distinct frames over 1,799
intervals at 59.907 FPS (16.693 ms average). Frame 2428 took 33.366 ms,
one floor violation before the save test. Its ready interval was 16.876 ms
after the prior frame had only 0.082 ms of margin. No 480p rerun this build.

### Build 268 transparent fragments and four-player saves

The NV2A alpha test rejects zero-alpha fragments for blended passes
with depth writes disabled. Alpha, additive and reverse subtract passes
all scale source color by alpha and retain the destination at zero.
Explicit cutout thresholds and depth-writing passes retain their rules.
The nearMarks record counts submitted impact fans whose bounds reach
within one forward unit of the camera. Both runs peaked at 81 nearby
fans. This measures neither covered pixels nor time saved.

Stock Xbox Chinese team Deathmatch with four process-local controllers
and paired pistols produced 1,800 distinct displayed frames per run.
Each run averaged 16.683 ms (59.940 FPS) over 1,799 intervals with zero
missed refreshes or intervals over 33.333 ms. Worst intervals were
16.706 ms at 480p and 16.705 ms at 720p. Different gameplay workloads
preclude attributing the difference from build 267 to one change.

At both resolutions the four views showed impact marks and HUDs, the
paired captures showed a flash clearing, and the menu returned to Select
Level. The 480p Save Sign On capture showed the first approval prompt.
All four approvals wrote generations 6 through 9 in order. Both 37,728
byte files per run passed independent checksum and generation checks.
These tests redirected saves to isolated files in the game directory.
The debug monitor could not list the ordinary E drive title directory.
The original Player 4 failure remains unattributed. Build 262 verified
one reproducible recovery case. Physical controller input and ordinary
save storage still require verification.

### Build 267 sight lifetime and respawning

The original playerOnGroundDie sets state 4 at 0x2805c8 and leaves
the manual sight flag intact. menuGfx at 0x20d028 reads the sampled
sight directly. The next playerTick clears crouch and aim for state 4
at 0x2815dc and 0x281620, then clears the HUD flag at 0x2817fc.
propDamage reads the aim bit at 0x272634 when scoring a lethal hit.

The native HUD previously suppressed the sight immediately on death.
The input loop skipped removed bodies, leaving aim set for delayed
damage until respawn. Retain the sight through the lethal tick and
clear both stances on the next simulation tick without moving the
death camera. The sightLife record counts deaths during aim, corresponding
HUD views, the last tick of each, manual releases by hand and local
respawns. Extra simulation ticks can still run between HUD submissions.

Both stock Xbox runs used process-local controllers to select Chinese
team Deathmatch, choose Pistol (x2) in the custom editor and request
respawns with Activate. Inspected the 720p weapon editor, both gameplay
captures, both pairs of third-seat right-hand flash and recoil crops
and the 480p return to Select Level. The flash cleared at tick 25 in
both runs. The log recorded releases on both hands. The captures do
not establish the left flash timing or accuracy of every shot.

| Mode | Manual releases R/L | Sight deaths / HUD views on death | Local respawns | FPS | Mean ms | Worst ms | Above 33.333 ms |
|---|---|---|---|---|---|---|---|
| 480p | 142 / 137 | 4 / 4 | 4 | 59.940 | 16.683 | 16.711 | 0 |
| 720p | 143 / 139 | 3 / 3 | 3 | 59.873 | 16.702 | 33.369 | 2 |

The last death and sight view on death matched at tick 1663 at 480p
and 1689 at 720p. At 480p all 6,367 manual rays matched sight views.
At 720p five of 6,404 rays intersected actors. There were 6,400 sight
views and one extra simulation tick, consistent with four seats aiming
during catch-up. Posthumous award attribution still needs a delayed kill.

Each run displayed 1,800 distinct frames with 1,799 gameplay intervals.
At 720p frames 2613 and 2630 took two refreshes. CPU draw took 3.633
and 3.806 ms. The respective GPU callback intervals were 17.888 and
17.020 ms, exceeding prior scan margins of 0.453 and 0.182 ms after
allowing for a normal refresh. No deferred swaps were reported.
This does not isolate the GPU cost to a particular effect. All four
isolated profile updates succeeded in each run. Both warm reboots
restored the debug shell. Installed and read back the ordinary XBE.

### Build 266 manual sight

The original playerTick passes one eye ray to bgLineTest at 0x283aa0,
stores the contact at 0x340 and writes its validity at 0x33c. Each
playerFireShots reads that result at 0x28ed24. Build 149 and later
looked up a target separately at each hand release, after the muzzle
check, and limited the ray to the camera far plane.

The native simulation now resolves one eye ray per active aiming seat
per tick after character contact preparation and before weapon updates.
Both hands use the same hit point, with convergence from their own
origin, or retain the original off-center ray on a miss. Each hand
still checks nearby cover, applies spread and resolves damage separately.
Automatic assistance and hip fire keep their own direction rules.

The original search initializes its squared distance with FLT_MAX.
Use the room envelope diagonal plus two body heights with a minimum
of 1,000 world units for finite segment tests. The sightSeats log
counts queries and manual releases by seat, the level reach and hits
past the camera plane. Converted geometry and target poses still need
comparison with original contacts.

At 720p on Chinese, four process-local controllers produced 757, 757,
276 and 186 active aiming ticks. Query counts matched each seat. The
1,976 rays returned 1,793 surfaces and 183 misses. The HUD counted
1,975 sight views. It gates on actor activity after damage, while the
query runs before damage. The log does not identify the unmatched tick.
The capture before pause showed offset green sights on the two upper
views and no sights on the lower views. Two local death messages and
no local respawn requests were recorded. All four players crouched for
50 ticks each and released 30, 18, 8 and 4 manual shots respectively.
The third player's pistol flash cleared between frames 1027 and 1028.

At 480p, all 2,359 queries matched the per-seat aiming ticks and hit
surfaces. The HUD recorded 2,358 sights. Inspected the second and fourth
players' offset sights, consecutive third-seat flash and recoil crops,
and return to Chinese. The four players fired 55 manually aimed shots.
Neither run demonstrated manual actor or base contact, a two-hand
release, or a hit beyond the old plane. Physical stick feel and trigger
thresholds remain open.

Each four-player Chinese team Deathmatch with six bots displayed 1,800
distinct gameplay frames, averaging 59.940 FPS and 16.683 ms across
1,799 intervals. Worst intervals were 16.711 ms at 480p and 16.707 ms
at 720p with no missed refreshes. Both saved four isolated profiles
and returned to the debug shell by warm reboot. The installed ordinary
build was read back without launching.

### Build 265 native command submission

Build 264's four-view match averaged 93,243 NV2A words per rendered
frame including pauses. Each method was copied separately after shared
room and actor preparation. The final view could stay in CPU memory
while the renderer encoded effects, weapons and HUD. At the floor miss,
successive GPU callbacks were 17.052 ms apart with only 0.067 ms of
previous scan margin. The delay includes interrupt scheduling. No one
stage can be assigned the entire miss.

Display now publishes each world view before preparing the following
pass and publishes effects before foreground work. It validates each
method, reserves complete methods within the current safe ring window
and copies adjacent methods together. Links, returns, ring boundaries
and publication close the current span. The CPU still resolves links.
Draw order, depth ownership, viewport clipping and assets are unchanged.
The transfer log includes ring waits within CPU copy and traversal
time. The drawStages log divides CPU draw time for the worst displayed
gap and sampled misses. Neither counter measures GPU execution.

A separate synthetic model checked word order across 10,000 layouts
with discontinuities, small ring windows and 2,048-word methods.

At 720p, the 2,231 rendered match and pause frames averaged 6,555
methods in 672 copies, with 4.536 ms in command transfer within 5.432 ms
of draw time. This run averaged 653 draws against build 264's 888.
The difference in workload prevents assigning a specific saving to the
submission change. Command traversal remains a major CPU cost.

Inspected 720p character readiness, four gameplay windows, level selection
after results and the third seat's pistol at frames 1027 and 1028.
The flash disappeared on the second frame and the socket moved from
(416,651) to (434,656) as recoil and slide motion started.

On the stock Xbox, each four-seat Tomb team Deathmatch with six bots
used process-local input, displayed 1,800 distinct gameplay frames and
had zero missed refreshes across 1,799 intervals.

| Mode | FPS | Mean ms | Worst ms | Above 33.333 ms |
|---|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.710 | 0 |
| 720p | 59.940 | 16.683 | 16.706 | 0 |

At 480p, transfer averaged 4.952 ms within 5.878 ms of draw time,
with 7,194 methods in 741 spans. Inspected gameplay, the flash clearing
between frames 1027 and 1028, pause, the save prompt and Select Level.
Both runs saved all four isolated profiles and returned to the debug
shell by warm reboot. Installed and verified the ordinary XBE without
launching. These short runs leave sustained load, other arenas and
modes, and the physical controller path open.

### Build 264 character shutter and animation

The original fxSelectCharGfx blends the white flash, changes mode at
0x238d64 and draws two masks. Build 264 used black in error. The Xbox menu previously submitted
all three rectangles in a single alpha batch. Flush the flash and draw
the masks with blending disabled, then restore alpha for menu text.
The brief slit at the midpoint is part of the transition. A missing
character after the shutter reopens would be a separate failure.

The installed roster maps Malone to action 691 and exit 692. The action
ends at 3.667 seconds with root X at -2.955. The exit starts at X zero.
The original tlhAdjustChrPosition excludes actor 1 from its offsets.
Preserve clip travel and record the last action and first exit menu
ticks when releasing the previews. The log uses absolute menu ticks,
which can advance by several steps between rendered frames.

On the stock Xbox at 720p with process-local input, the second seat
showed a narrow gray strip at tick 952 and the full actor again by
1174. Malone was near the left edge at 1174 and centered at 1201.
Her action began at 964 and ran through 1184. The exit began at 1185.
These captures confirm the transition and clip timing. Exact original
framing and external video remain unverified.

The reconnect sequence cleared pending acceptance and the ready prompt.
The host initiated the match with a fresh press. Four-player Tomb with
six bots displayed 1,800 distinct frames across 1,799 intervals, averaging
16.693 ms (59.907 FPS). Frame 1556 missed the floor at 33.369 ms.
The GPU ready interval was 17.052 ms after just 0.067 ms of margin on
the previous frame. No other interval missed a refresh. All four isolated
profile updates succeeded. Inspected the gameplay and returned Select
Level captures. Warm reboot restored the debug shell. The ordinary XBE
was installed and read back without launching.

### Build 263 character selection after a disconnect

The reconnect notice froze carousel motion but retained the pending
acceptance and the previous all-ready flag. This let an interrupted
selection finish without new input, or a fresh Start immediately after
reconnect start a match before the host saw the restored prompt.
Character selection now discards queued confirmations while preserving
the current actor and stage. Recompute readiness on the first visible
character screen before allowing a new host edge. Existing physical port
ownership and the raw reset chord check are unchanged.

The selectInterrupted log records the previous Ready prompt and the
mask of pending confirmations cleared. Compile-time checks cover
interrupting the incoming animation and retaining the new actor.

A stock 480p Xbox run with four in-process pads pressed Start four times
at game type before A. During the third player's incoming animation the
fourth pad disappeared. The game logged clearedSeats=4. On reconnect
player three was still choosing Lt. Christine Malone. Simultaneous host
Start and player three Back returned that seat to Yellow selection. The
host could not launch while the third seat reconfirmed. Another fourth
pad loss cleared the all-ready prompt. Holding Start from the first
restored selection update left Start Game visible. The only launch was
the fresh press at character selection update 345.

Inspected both reconnect notices, recovered selection, team cancellation,
ready, held and released screens. At menu tick 1127 Malone was partly
outside the left edge of her seat, back on stage at 1155. Preview clips
retain root travel. Check the original framing and exit animation before
changing that behavior. Physical pad replacement remains unverified.

The four-player Tomb match with six bots displayed 1,800 gameplay frames
at 59.940 FPS, mean 16.683 ms and worst 16.713 ms. All 1,799 intervals
took one refresh. Results returned to setup and a warm reboot restored
the debug shell. The ordinary build was installed and read back without
launching. This specific reconnect test ran only at 480p.

### Builds 261 and 262 save recovery

The user verified audible playback on Xbox. Historical reports describing
what a specific diagnostic capture could establish still apply to that run.

The settings and profile writers chose their destination from generation
parity. A backup restored under the opposite filename could therefore be
the target of the next write. Both now retain the slot holding the newest
valid record and advance to its sibling only after a successful write.
They refuse to wrap generation to zero, which the readers reject.

The isolated 480p test used build 260's generation 9 under players0 and
a 12,743-byte prefix under players1. Build 261 loaded all four profiles,
but the stream reader attempted to read past the short record. The scan
reported a read error, valid mask 1 and writable 0. Player four saw Save
failed. The original complete copy remained byte-identical.

Build 262 uses the size of the opened file and bounds every read. A short
record with no valid format can be replaced when its sibling validates.
Open, size, transfer and close errors still prevent writes. No valid copy
among existing files also prevents writes. Profiles and settings retain
the existing legacy sizes and checksums. MapMaker uses the same bounded
reader for its variable-length records. The profileBanks log distinguishes
bytes read per slot, validity, selected generation, next slot and I/O status.

On the stock Xbox, build 262 loaded the same pair at 480p. It reported
37,728 and 12,743 bytes, valid mask 1, writable 1 and no I/O error.
All four names appeared in Sign On. Only player four accepted the result.
Generation 9 stayed byte-identical and generation 10 replaced the short
copy. After a warm reboot the 720p run selected generation 10, reported
valid mask 3 and wrote generation 11 to slot zero. Generation 10 stayed
intact. Both runs returned to Select Level. All bank checksums passed.

Player four's Arcade history advanced from one match to two and then
three, with 5,400 ticks and three Tomb visits. Byte comparisons allowed
only the generation, checksum and that player's Arcade history, combat
and Tomb visit fields to change. Every other byte matched. Tests used
isolated files and in-process pad samples. Physical power loss, genuine
disk faults, settings and MapMaker recovery still need separate evidence.

Each four-player Tomb match with six bots displayed 1,800 gameplay frames,
1,799 intervals at 59.940 FPS and 16.683 ms mean. Worst was 16.709 ms
at 480p and 16.708 ms at 720p, with no gameplay floor misses. Both warm
reboots returned to the debug shell. The normal XBE matched on readback
and was left unlaunched.

### Build 260 results, pause headings and music lifetime

The original topmenuGfx (0x20dd58) selects ten strings through the
halfword table at 0x32a220. IDs 1034 through 1043 were checked against
the supplied game. The two opponent labels replace # with the player
number. Pause and results now share the green heading and cursor images
on these pages. Paging remains available without a fraction in the
heading. Story, Challenge, Last Stand and Awards still need capture
checks. The table body, pagination and footer prompts need comparisons
with original play.

Build 259 reported its first music starvation at completion 195 of 195
on the 720p test. Capture 2929 was still clean. The last submitted frame
was 2959. Between exiting the test and retiring music, synchronous roster
and session reports ran for about two seconds. Six stereo 32 KiB packets
at 44.1 kHz cover only 1.115 seconds. Retire the stream at teardown
before either report, preserving music across pause and results when
the mode calls for it. The musicBoundary record compares the final frame
with the retired stream. This cannot establish the exact cause of the
earlier event or the sound at the speakers.

The private test now confirms End Game after tick 1800, visits results
tabs on independent seats, readies each player, accepts the four isolated
updates and waits for the level selector. At 720p the captured tabs
showed Statistics, P2 Losses, P3 Kills and Scores. Save Sign On showed
the first profile and A Yes / Y No. Select Level returned to Tomb with
Deathmatch selected. The final and retired stream counts both read 212
with zero starvation.

At 480p all four initial score panels highlighted their own teams.
Player one entered the waiting view while the others continued browsing.
The same four tabs, save prompt and return to Tomb were visible. Music
returned 213 packets by the last frame and remained at 213 after retirement
with zero starvation. Neither run measured audible output.

Each run advanced the ready mask through 1, 3, 7 and 15. Four individual
acceptances produced generations 6 through 9. Both archived banks per run
passed their checksums. Generation 8 held three approved Arcade results
and no fourth result. Generation 9 retained the first three and contained
one game of 1,800 ticks for each of the four profiles. Reloading those
results, declining saves and recovery after interruption remain open.

| Tomb team Deathmatch, four players and six bots | FPS | Mean ms | Worst ms | Above 33.333 ms |
|---|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.708 | 0 |
| 720p | 59.940 | 16.683 | 16.710 | 0 |

Each run displayed 1,800 distinct gameplay frames and 1,799 intervals.
The figures exclude menu and pause captures. Both warm reboots returned
to XShell and XBDM. The ordinary XBE was read back without launching it.

### Build 259 display interrupts and score panel

In build 258 the GPU service loop could acknowledge a new vertical blank
with the interrupt line masked. This skipped the ISR's buffer selection
and could cost a refresh even with a ready frame. The ISR now passes a
single-use indication of the blank it saw. If another blank arrives in
the main service loop, leave it pending and restore interrupts so that
the ISR selects the buffer. Only confirmed PCRTC_START ownership permits
normal retirement. The queue log reports deferrals since the preceding
scan alongside the existing aggregate. The 28-byte scan layout is intact.

The previous HUD restarted the panel whenever the displayed team value
changed. Continuous BagTag possession therefore held the score offscreen.
The simulation now requests it for the local Deathmatch killer (184 ticks,
0x272620), BagTag carrier (304 ticks, 0x21d8f8) and scoring side on bag
delivery (304 ticks, 0x26b1c0 and 0x26b284). The original hudShowScore
at 0x2b0f70 starts at one, retains elapsed time during entry and hold,
and mirrors the exit on another request. Last Stand remains fixed open.
Compile-time checks cover sustained possession, expiry and a repeat kill
during exit. Bag modes still need visual confirmation on hardware.

On the stock Xbox each Tomb team Deathmatch run had four players, six
bots and 1,800 distinct gameplay frames. All 1,799 intervals per size
took one refresh, averaging 16.683 ms (59.940 FPS). Worst intervals
were 16.705 ms at 480p and 16.709 ms at 720p. There were zero deferred
swaps and zero floor misses in play. Menu and pause capture stalls are
excluded. These short samples cannot establish the cause of older misses.

Inspected both gameplay views and the third seat's muzzle at ticks 24
and 25. The flash cleared and the gun moved back. At 480p the fourth
seat showed Score 1 beside Rank 2nd. Other seats showed rank only.
Pause setup and team scores still use different arrow styles. The 720p
session logged one music starvation at packet 195 with no device errors.
Both warm reboots returned to the debug shell. The installed manual XBE
matched the staged copy on readback and was left unlaunched.

### Build 258 room submission and display queue timing

The 720p misses in builds 254 and 257 had different CPU costs. Both
reported completion after more than a refresh from submission. The
previous renderer sent the deepest rooms first, including their blended
surfaces, before submitting camera-room walls. This gives the depth
buffer little opportunity to reject occluded fragments. Savings depend
on coverage and GPU scheduling and cannot be inferred from these gaps.

World::draw now walks the existing visibility depth groups from the camera
outward for opaque surfaces. It preserves room order at equal depth and
the authored order inside each room. A second traversal draws decals,
glass, fading actors and other blended surfaces in the existing back to
front order against the completed depth buffer. Shared room preparation
records both passes' view masks, including rooms with only decals. The
sky still precedes both passes. Check coplanar seams across rooms,
transparent surfaces and camera motion in other levels separately.

The portalPass record counts submitted room passes and portal depth
groups. For each reported display gap, queue derives spacing of successive
submissions and successive PB_FINISHED callbacks from the previous and
current scan times and queue ages. The latter includes interrupt latency.
The worst frame may also occur in the first eight floor misses. Count
each frame ID once within a match. Offline checks covered 8,007 sorted
depth distributions and 10,000 synthetic timing pairs. Neither proves
hardware behavior.

Stock Xbox Tomb team Deathmatch, four process-local pads and six bots,
produced 1,800 distinct gameplay frames and 1,799 intervals per mode.

| Mode | FPS | Mean ms | Worst ms | Above 33.333 ms |
|---|---:|---:|---:|---:|
| 480p | 59.940 | 16.683 | 16.713 | 0 |
| 720p | 59.873 | 16.702 | 33.370 | 2 |

At 720p frame 1300 became ready about 0.09 ms after the next expected
refresh. Frame 1305 was ready before the preceding scan and still waited
two more refreshes. One deferred swap was recorded for the entire run.
The aggregate cannot identify its frame. No skipped, lost or untagged
gameplay frames were recorded. The strict floor remains open.

At 480p the second shutter narrowed to a gray strip during the change to
team selection. The subsequent teams image showed all four characters
with player two on Blue. At both sizes the pause setup and second player's
rankings appeared alongside two waiting panels. Rankings still use text
arrows and a page fraction. Manual controls and audio remain unverified.
Both warm reboots returned to the debug shell. The ordinary executable
was installed and read back without launching it.

### Builds 256 and 257 pause setup and end game

mainsetup_pageTick reads the menu at 0x32aa60. The player-facing items
are 0x45f and 0x460, Setup Controls and Preferences. The native menu
reserves the first debug row and uses the two original labels. The
in-game editor shares the front-end button textures, prompt parsing and
row flags. Profile names and values stay literal. The underlying settings
editor still uses a simplified grid and text for stick and trigger names.

endgame_pageTick uses the string at offset 0x6f8 for a regular game.
The confirmation table at 0x32a990 puts Cancel and Confirm at -140 and
+140 from center on the same row, with the horizontal split shift applied
by std_menumake. The navigation links are 0,0,0,2 and 0,0,1,0. Only
Right from Cancel and Left from Confirm change focus. Cancel starts
selected. The original MapMaker test exit at offset 0x6fc is separate
from a match on a saved map and remains unverified.

The optional capture mask now supports 64 IDs. The new IDs 32 to 34
record the End Game tab, focused Confirm and custom binding editor while
globally paused. Focus changes are recorded in Timesplitters.log.

Build 256 on stock Xbox at 480p used process-local input on port three.
Inspected solo Tomb gameplay and the same view under Pause without the
normal HUD. Checked Setup, Controls, Custom, Preferences, End Game,
Cancel and Confirm. Cancel resumed play at tick 600. A second pause at
899 showed a changed scene. The two isolated 37,728-byte banks passed
the native checksum. Generation 3 had Inverse Look off and Auto Aim on.
Generation 4 had both off. These captures also showed a thin line in
spaces between full-size words. All five installed fonts store a one-row
placeholder at (0,0) for spaces. Build 257 advances and kerns spaces
without emitting vertices, including credits and legal lines. Additional
diagnostics distinguish reconnect with held buttons from release.

Build 257 at 720p loaded those same isolated saves after a warm reboot.
Controls and Preferences showed Inverse Look and Auto Aim off before
editing. The captions had clean spaces. Generations 5 and 6 passed the
checksum after restoring each setting in turn. Following Cancel, input
on the third port was disconnected inside the game. Inspected Reconnect
Controller 3, Release Buttons and Player 1 Press Start at simulation
tick 729. The session resumed on a new press and paused again at 928.
This exercises the game-side state machine. Physical hotplug, vibration,
audible sound and the hardware reset chord remain open.

| Solo Tomb | Frames | Intervals | FPS | Average ms | Worst ms | Over 33.333 ms |
|---|---:|---:|---:|---:|---:|---:|
| 256 at 480p | 899 | 897 | 59.940 | 16.683 | 16.711 | 0 |
| 257 at 720p | 928 | 925 | 59.875 | 16.701 | 33.367 | 1 |

The first floorMiss record identified frame 610 at tick 72. It spent
2.019 ms drawing with zero ring wait, 30.766 ms from submit to ready
and 15.961 ms from ready to scan. These overlap queued work. The record
does not isolate the reason for the delayed presentation. Both tests
ended in the debug shell by warm reboot. The manual 257 XBE was read
back unlaunched. Confirming a real end, the MapMaker branch, multiplayer
editing and long lists still need separate checks.

### Builds 254 and 255 pause and waiting views

The 480p build 252 capture showed the waiting title touching the rank
panel. The native port applied the six-row settings layout to all pause
states, with an extra player timer, resume prompt and Start Menu text.
The original pause_pageGfx at 0x2110c0 jumps directly to drawPause.
That function uses string 0x1184 in the English table, centered at
viewport midpoint minus ten, with font 0 in multiplayer and 2 alone.
main_pageGfx uses the same draw for waiting seats, then string 0x698 at
the bottom minus thirty. ingamemenuRestart supplies 0x64646480 and 0x40
for the waiting text and outline. The native HUD now handles these two
states separately from the editor and results. The active heading uses
the two cursor textures, heading colors and width thirds in topmenuGfx.
Pause input, ownership and resume rules are unchanged. The pause log
records a waiting mask in addition to the browsing mask.

Build 254 showed centered captions in four views at both resolutions and
the name entry clear of the logo at 480p. The heading arrow crossed Rank
at 720p. ingamemenuPause opens a page for each seat, including waiting
players. frontTick updates the page count at offset 0x14 used by frontGfx
at 0x22cd54. hudGfx checks this count at 0x2b2f98 after drawing damage and
branches to the exit at 0x2b3554 when nonzero. Build 255 keeps damage
under the tint and skips ordinary HUD elements and radar projection in
covered seats. Other views remain live.

Four-player Tomb Deathmatch with six bots, process-local input, 1,800
distinct frames and 1,799 displayed intervals per sample.

| Build | Mode | FPS | Average ms | Worst ms | Over 33.333 ms |
|---|---|---:|---:|---:|---:|
| 254 | 480p | 59.940 | 16.683 | 16.704 | 0 |
| 254 | 720p | 59.741 | 16.739 | 33.369 | 6 |
| 255 | 720p | 59.940 | 16.683 | 16.718 | 0 |

The 255 gameplay capture shows rank panels, a partially visible score
at seat four's left edge during the slide and a damage ring. Check slide
timing separately. Pause retained the damage ring on the darkened scene,
hid rank and score, and showed the active arrows and three waiting labels.
The log reported browsing mask 1 and waiting mask e. No floor misses
recurred, so the new miss records still need a live example. All three
runs returned to the debug shell after a warm reboot. Manual 255 was
installed and read back unlaunched. The final pause fix still needs
480p, solo, personal menus, resume and physical controller verification.

On build 254, frame 1661 took 13.727 ms to draw including 4.257 ms of
command ring waits. Submit to ready took 18.336 ms and overlaps other
work. This cannot explain all six misses. Build 255 retains the first
eight violations in memory until match end alongside the worst interval
and total count. A pause fix cannot explain gameplay timing changes.

fxSelectCharTick multiplies elapsed ticks by the two floats at 0x3ac9dc
and 0x3ac9e0 (4.8 and 1/60). fxSelectCharGfx doubles the phase, folds
it at the midpoint and multiplies by half the window height. That agrees
with the native shutter timing curve. Exact bar color, blend and edge
rounding still need comparison with a synchronized reference.

### Build 252 character selection and shared UI checks

The Arcade stage and labels used a seat starting at y=0 for one and two
players. The shutter reserved a 32-unit heading that Arcade does not draw.
All three now derive their bounds from Menu::previewSeat. The camera still
uses only the part above the label. Three and four seats already agreed.
The change preserves the heading for non-Arcade one- and two-seat pages.

drawSelectCharArrows (0x236e60) shifts the minimum span by the size flag.
guiDrawImage (0x22e548) reads image dimensions directly. Keep the cursor
art at its own size when the distance between selectors shrinks. A black
background alone is insufficient evidence of a bug. chrsets_pageDraw
draws list boxes, while the null Arcade name anchor skips its row fill.
Check the text pointer, focus, draw operation and color for each widget.

The stock Xbox ran the ordinary menu path with four process-local pads
and isolated saves. Build 252 at 480p showed a collision between the
second name and logo during simultaneous keyboard entry. The original
signon_pageDrawBefore calls pagebackgroundGfx at 0x23f14c. Page 0x356440
retains the compact logo. Build 253 reserves the header in both rows for
three and four seats. Keyboard spacing drops from 17 to 14 logical units
and the list scrolls after six visible rows to fit its heading and help.
These dimensions are a native fit, pending original placement comparison.
One- and two-seat lists, keyboards and MapMaker spacing are unchanged.

Inspected the 480p title without solid count tiles, four sign-on panels,
keyboard, game type, level, Teamplay, four character stages, staggered
shutters, four team colors, host Start Game, loading, gameplay and pause.
The roster grew from six to ten. All four seats were ready before launch.
Seat 3 lost the flash between ticks 24 and 25 and the pistol kicked back.
The pause heading and score area are close together and still need a
reference check. The split test cannot verify shutter coverage in 1P/2P.

At 720p on build 253 the four names cleared the logo and the bottom
keyboard fit on screen. Both resolutions captured the nearly closed
second shutter as a narrow gray slit. The later team captures show all
four models again. fxSelectCharGfx draws the flash and two shutter bars
(0x238d5c, 0x238d8c, 0x238db4). Exact opacity and timing against original
video remain open. Verify long profile lists and the revised keyboard at
480p separately.

Each Tomb Deathmatch sample had 1,800 distinct gameplay frames, 1,799
intervals and six bots. Both warm reboots returned to XShell and XBDM.
The manual build 253 was installed and read back without launching.

| Build | Mode | FPS | Average ms | Worst ms | Over 33.333 ms |
|---|---|---:|---:|---:|---:|
| 252 | 480p | 59.940 | 16.683 | 16.709 | 0 |
| 253 | 720p | 59.940 | 16.683 | 16.706 | 0 |

### Builds 250 and 251 inline Xbox controller prompts

textPrint at 0x2025d8-0x20268c measures and draws button images in the
text flow. The installer already substituted Duke artwork before converting
the texture catalog. Matched the packed base-level RGB values against all
eight supplied replacement textures. The menu now loads B, A, Y, X and
White and includes their widths when centering and fitting prompts.
Button labels follow native controls, including X for copying a bot
setting and White for removing a weapon. Only designated action lines
parse standalone button names. Player names and keyboard input stay text.

Inspected build 250 at 480p on the Xbox using isolated saves and input
inside the game. Sign-on showed A Select and Y Back with button images.
The name A stayed a letter on the keyboard. Game type, level, options,
bot and weapon sets, the focused bot skill, character selection, team
selection and Start Game all showed the expected A, X or Y hints.
Enabling Teamplay showed four color bands with three red and three blue
bots. Changing to Blue put the fourth figure on blue. Logs confirmed
team 2, then Ready and a separate launch. Inspected loading, consecutive
flash and recoil captures, death message and pause. Tomb Deathmatch
displayed 600 distinct frames at 59.940 FPS, 16.683 ms average and
16.716 ms worst, with no intervals above 33.333 ms.

The 480p capture exposed a small team label. chrplayer_pageDraw selects
font 2 at 0x237354 and checks the size flag separately at 0x23738c.
The font record at 0x3198a8 + 2 * 24 has height 16. Build 251 passes
the seat scale to the label layout and uses the scaled height for the
team gradient. Existing gameplay HUD labels keep their own half scale.

On build 251 at 720p, inspected the custom weapon editor showing A Add
Weapon, White Remove Weapon, Y Back and the down arrow. The team frame
showed full-size BLUE above the prompts and four figures on blue. Start
Game appeared separately. The muzzle flash cleared on the next captured
tick as the pistol recoiled. The 600 displayed gameplay frames averaged
59.940 FPS and 16.683 ms, worst 16.699 ms, with no floor misses.
Both tests used process-local input on stock hardware and ended in the
debug shell after warm reboots. The manual XBE was read back unlaunched.

Open checks include split-screen scales, Escort, physical controls, audio,
B and secondary menus. Start, Black, triggers and stick hints still use
words. Pause and results have separate text paths. Build 251 at 480p and
busy four-player play still need verification.

### Build 249 Arcade roster strip

drawLittleGuys (0x235de0) draws one strip after all character views and
skips Last Stand. drawTeamPlayers (0x235998) adds players at team selection
or Ready. drawTeamBots (0x235b00) filters enabled slots by availability.
Both use cursor images 22 and 23 with a shadow offset of (3,1). All 80
roster.xrc silhouette flags matched the source table at 0x3650f0, stride 44.
The installer validates both 16 by 16 images. The preview reads the flags
without loading bot meshes. Timesplitters.log records roster count, team
mask and ready bits on state changes.

On the stock Xbox at 720p, process-local input took the ordinary menus
through Tomb Deathmatch. Inspected six bot figures before confirmation,
seven figures with Start Game, the centered character clear of both arrows,
and consecutive shot and recoil captures. The log confirmed the count
change. Gameplay displayed 600 distinct frames over 599 intervals at
59.940 FPS, averaging 16.683 ms with a 16.693 ms maximum and no floor
violations. The shell and debug monitor returned after a warm reboot.
This sample does not explain the earlier 720p miss.

Checked the horizontal bounds of figures for 3,875 count distributions
across one to four groups with up to 14 participants. Team colors, Escort
captions, split views, Last Stand suppression and the 480p strip still
need hardware checks. Physical pad behavior and audio remain unverified.

### Builds 245-248 review of Setup Bots and Arcade character selection

Compared the two supplied build 245 frames to SLUS_200.90. Addresses
below are original code or data. A source match alone does not establish
that each state or animation looks right on the Xbox.

| Setup Bots element | Original behavior and current status |
|---|---|
| Backdrop, logo and heading | pagebackgroundGfx chooses normal front effects. The upper left fade and outlined title at (32,10) are intentional (0x230910-48). Motion, logo registration, font scale and phase still need a synchronized reference. |
| Current Bot Set and Default | The menu starts at (64,32) at 0x353b48. The native row still uses inset positions, a shared selection ramp and generic value placement. Check the selector and the highlighted face against the original widget. |
| Available and preset lists | chrsets_pageDraw draws both frames and a separator for each slot. The inactive black fill is deliberate. The left column dims on presets. Only the headings use outlines. Bot names at x=66 and 290 use textPrint. Disabled names use 0x20202040. |
| Stars, state and teams | Use original cursor images for the five skill arrangements, tick, cross and team warning. Empty slots skip icons. Team colors come from 0x32c380. Check non-default skills, team separators, unavailable teams, Escort labels and mode-specific warnings separately. |
| Scrolling, focus and moving | Scroll images 5 and 6 are gated by custom set and scroll position (0x2343a4). The preset has no down marker. The selected cell uses a pulsing fill and border. Confirm both endpoints of a pending move and the source border. |
| Help and exit | Original rows start at 32+162 and 32+174. Text substitutes Xbox button names. Button graphics, alignment, pending moves and disabled actions remain open. |

| Arcade character element | Original behavior and current status |
|---|---|
| Stage and character | Mode 2 omits the ordinary logo and page title (0x23072c). drawChar and fxSelectCharGfx provide the model and shutter. The current camera and lighting use native constants. Framing, height chart, floor, shadow, props, pose, animation and voice timing need reference comparison. |
| Name and blue panel | chrplayer_pageTick selects 0x353d88 or 0x353dd8. The first text ID is zero, whose pointer at 0x313750 is null. std_menuitemmake writes that pointer at 0x22d95c. The branch at 0x2370c0 therefore skips the fill. drawCharName centers the name and alternates white and cyan on bit 5 with a blue outline. |
| Selectors and labels | drawSelectCharArrows uses images 20 and 21 at a minimum span of 400 logical units before split scaling. The two-item menus contain no player prefix, profile name or roster fraction. Removed these additions from Arcade. |
| Prompts and Ready | Strings 0xb8-0xbb use OK and Back, with OK only for joining players at character selection. 0x353ce8 and 0x353d38 switch to waiting or Start Game and Back. Preserve deliberate acceptance. Team and handicap variants, split scaling and controller glyphs need verification. |
| Bottom roster | characterselect_pageDrawAfter calls drawLittleGuys. These were missing through build 248. See build 249. |

Cross-page checks remain for textPrint versus textOutline, page-specific
shadow colors, actual cursor assets instead of punctuation, viewport-relative
placement, button graphics, and row fills conditional on text and focus.
The same editor drawing rules apply to weapons. Its five slot gradients
use 0x3a1b80. Other pages require their own call and data checks.

Build 245 at 480p exposed blue outlines on the list entries. Build 247 at
720p showed plain entries, a focused skill cell and the corrected character
arrows. Its left arrow touched the character because the camera still used
the old left-side panel. Build 248 centers the Arcade viewport above the
menu row using the same per-seat bounds. This is a native framing choice.
The exact original projection remains unverified.

Original Xbox, isolated saves and process-local controls, Tomb Deathmatch.
Each run displayed 600 distinct gameplay frames, yielding 599 intervals.

| Build | Mode | FPS | Average ms | Worst ms | Over 33.333 ms |
|---|---|---:|---:|---:|---:|
| 245 | 480p | 59.940 | 16.683 | 16.695 | 0 |
| 247 | 720p | 59.840 | 16.711 | 33.367 | 1 |
| 248 | 480p | 59.940 | 16.683 | 16.706 | 0 |

Inspected the build 248 bot preset, focused skill, weapon list, character,
Start Game and consecutive shot and recoil captures. The centered stage
clears the arrows. The 720p missed interval was frame 1085 on build 247.
Build 248 at 720p, live controller input, audio and busy four-player play
remain unverified. Each test ended with a warm return to the debug shell.

### Build 244 menu backgrounds

The disc's player-count page at 0x3564e0 skips both selection ramps
at 0x2307b0. Its entries at 0x356460 have flag 0x100, with left edges
75, 225, 365 and 515 on row 186. nplayers_pageTick sets flag 0x40
on unavailable choices. std_drawmenuitemtext selects dim ink for
those entries and a pulsing face for the active choice. Removed the
extra selected and disconnected rectangles.

Removed the common panel fill behind sign-on, character previews,
pause, briefing and result text. The pause viewport tint uses 0x40
from main_pageGfx at 0x212134. The initial reading of the Arcade
fill at 0x237138 missed a null pointer guard. See build 247.
Story and Challenge go to drawCharName directly. Keep the standard page ramps, HUD value boxes
and zoom frames. stringeditDraw, weapons_pageDraw, chrsets_pageDraw
and mmDrawPopup explicitly draw boxes. These use the mm_edge tiles
and packed colors in place of the generic gradient. Exact geometry
and state-dependent fills in these editors, saved-name row colors,
split-screen setup, controls, results and MapMaker still need comparison.

Both builds linked. On stock hardware the private 480p sequence showed
the title, sign-on and pause text directly over their backgrounds.
The Story preview still had an Arcade selection strip. After restricting
it to Arcade, the 720p capture showed Captain Ash's name without the
strip. The framed keyboard remained visible. The final Story strip
change was verified at 720p only.

| Tomb Easy, one player | Distinct frames | Average | Worst | FPS | Over 33.33 ms |
|---|---:|---:|---:|---:|---:|
| 480p | 600 | 16.683 ms | 16.694 ms | 59.940 | 0 |
| 720p | 600 | 16.683 ms | 16.701 ms | 59.940 | 0 |

Both short tests used process-local input. Each fired six rounds,
paused at tick 600 without advancing simulation, and showed the
Mauser flash clearing and barrel rising between ticks 60 and 61.
The 720p session logged one stream starvation. No audible check.
The host verified XShell and XBDM after each warm reboot. The manual
XBE passed byte-for-byte readback and was left unlaunched.

### Build 243 hardware verification

A private controller sequence ran through title, sign-on with an
isolated name bank, game type, Story, Tomb Easy, Captain Ash, Ready,
Start Game, loading, firing and pause. Full-frame synchronous saves
during the first run coincided with three missed frames including a
200.200 ms interval. That run cannot establish normal gameplay speed.

With full saves deferred to pause, 600 displayed frames in the Tomb
courtyard at each size averaged 16.683 ms (59.940 FPS). The worst
intervals were 16.698 ms at 480p and 16.705 ms at 720p. At 480p one
stream starvation was logged at packet 57. Audible output is unknown.
The fixed-size diagnostic crop initially rejected the 720p recoil.
Scaling the vertical margin to 108 pixels retained both samples.
The second 720p run also had 599 intervals, worst 16.698 ms.
In both validated pairs the flash cleared and the barrel rose from
tick 60 to 61. This checks the Mauser only. The scripted input cannot
verify physical controllers or the reset chord. The earlier Story
slow frames and busy four-player performance remain open.

### Build 243 automatic gun discharge

The 26 automatic placements resolve six primary weapon IDs at load time.
The native simulation counts time during scanning and tracking, then
uses gunRemoteFire's primary press delay within the aligned firing
window. It passes the posed barrel axis and muzzle socket to the shared
projectile pool. Shots have no player owner. Outgoing rounds skip their
mount during direct travel and can hit other destructible targets.
Rocket travel uses the existing room, trail and explosion handling.

Each discharge requests the positional weapon cue at the base and
reveals the rolled flash mesh for one simulation tick across all views.
Destruction hides both moving parts. The turrets log counts trigger
events, including attempts when the flight pool is full. Check the
exhaustion counter alongside it.

Both Xbox variants linked and the 112-file manual installation passed
validation. Offline checks covered the weapon lookup, source timing
fields and rotation about the socket. Verify actual cadence, travel,
damage, audio, flash visibility and clearing, and frame times on Xbox.
The three player-operated gun sites still need their control path.

### Build 242 automatic gun search and articulation

The installer now extracts the original object pivots and muzzle points.
The XGS2 catalog replaces XGS1. Deploy levels/guns.xgs with this XBE.
The automatic gun and deer meshes share the stationary mount and moving
head layout. Each head uses a separate rigid placement and the original
pivot. Destruction hides the head when the base switches to the wreck.

remotePropTick sweeps over the target plane, tests the player seats in
order and retains the last clear candidate. The native simulation reads
range, limits and speed from the placement, approaches tracked angles
by four degrees and returns to the previous scan by two degrees. It
rechecks visibility at 300 ticks. The turrets log distinguishes acquired
targets, tracking, aligned firing windows and returns. The roll draw is
consumed once per live automatic gun per tick.

Both builds compiled. Offline checks cover 29 placement records and the
sweep inputs of 26 automatic sites. The current target eligibility uses
active local players. Original status exclusions, pose orientation,
visibility, room membership and timing still need verification. Automatic
discharge and flash rendering and the player-operated gun are outstanding.
This change has no measured hardware result.

### Build 241 automatic gun destruction and objective damage

initDamagedProps pairs 420 with 421 and 423 with 424. The native match
loads the corresponding wrecks before play and keeps the guns out of
static scenery commands. Direct rounds, melee and projectile impact
checks use the intact placement bounds. Automatic guns take full damage
and switch mesh once cumulative damage exceeds one. Model 425 remains
outside that set. Last Stand completion still counts only its objectives.

propDamage at 0x27283c applies 0.055 to models 201 and 202, including
melee input of 0.4. Previously the native code used unscaled damage.
explosionDamage tests the placement X/Z and center height, multiplying
falloff by 2.3 for automatic guns and 0.5 for ordinary damageable props.
The two gun callbacks produce separate offsets, blast styles and sound
ranges with smoke burst 15. The scenery log counts destroyed guns.

Both Xbox builds compiled. The installer checks both damaged meshes.
The original data confirmed the factors, cues and smoke parameters.
Verify collision accuracy, lighting, room edges, sound, explosion chains,
objective pacing, frame time and memory on hardware. Bounds are an
approximation. Gun operation, targeting, articulation and fire remain open.

### Build 240 mounted and automatic gun placement

lvLevelSetup at 0x2296f4 reads a separate table of 64-byte records.
The previous installer omitted all 29 placements. The new levels/guns.xgs
catalog retains their creation masks, models, weapon IDs, position, yaw,
target and additional parameters. The level reader selects by mode and
difficulty before handing the placements to the native scenery renderer.
The gunSites log reports selected placements before scene construction.

The installer checks meshes and placement counts for Arcade levels 9,
12, 13 and 24 and Story levels 5, 8, 14, 21, 24 and 27. The source
contains placements even where a mode is unavailable. Do not force
those placements into other modes. Both the catalog and XBE are required.

This is the initial rigid placement only. Articulated aiming, activation,
player operation, automatic fire, collision, damage and destroyed forms
remain outstanding. Check orientation, visibility, memory and frame time
in play after those behaviors are implemented.

### Build 239 Last Stand destruction particles

The mode 6 calls at 0x274d9c and 0x274e20 request burst records 19
and 18 respectively. Blue bases use star2 with additive blending for
84 ticks. Barrels use explo_02b with alpha blending for 120 ticks.
Both assets are present in the converted texture bank. The match requests
them only for this mode unless another effect already needs star2.

The shared trail pool stores the initial velocities, spin and position.
Each particle uses four random draws. Movement, gravity and bounce at the
prop elevation advance on the game clock. Each viewport selects shared
billboards. The scenery log includes groups, sprites, per-view submissions
and bounces. Offline checks cover the original records, texture names and
pool capacity at each split. Verify appearance, ordering under overlap,
actual lifetimes, timing and hardware memory use in play.

### Build 238 base and barrel damage chains

The original baseDamage passes the initiating attack class and attacker
to particleNewExplosion at 0x274d70 and 0x274df8. The Xbox paths for
direct fire, punches and blast damage now retain both fields when the
target breaks. The resulting explosion participates in damage at ticks
6, 36 and 66 and the mine check at tick 18. Its sound and sprites
still start once. The delayed blue base sound uses the same destruction
record. Storage is sized once from the level target count and independent
of projectile capacity. The scenery log counts destruction and pulses.

Verify attribution, cover, overlapping blasts, cue timing and match end
on hardware. The additional mode 6 debris from particleNewBurst at
0x274d9c and 0x274e20 remains outstanding. Timing and cost are unmeasured.

### Build 237 mine chain reactions

The original explosionDamage at 0x2752b4 calls bulletExplodeMines when
blast age crosses tick 18. The native projectile event history now checks
mines strictly inside 4.5 units, using the full segment from the mine to
the blast and the original zero collision mask. Kinds 14 and 15 burst
with their own shooter, audio, smoke and delayed damage. Kind 16 advances
to release stage two only if it has not already started releasing.
Surviving flights retain their order. New blasts get their own delay.

The burst log counts detonations, releases and blocked paths. Verify
multiple overlapping blasts, moving attachments, cover, sound and frame
times on hardware. This covers projectile events. Standalone visual
effects such as base destruction still lack a corresponding damage event.

### Build 236 blast range

The original explosionDamage subtracts eight from the projectile kind
at 0x2751f8. Its table at 0x3a80e0 selects radii of three for kinds
8-9, four for 10-12 and five for 13-18. The default also uses five.
The previous four-unit cap shortened the damage falloff and excluded
targets in the outer unit. The shared simulation now uses the full
range for actor selection, obstruction checks and actor and base damage.
The burst log counts unobstructed contacts at distances from four up
to five per pulse, before damage acceptance. Verify damage through
cover and at each boundary on hardware. Lighting, chain reactions,
simultaneous sounds and the cost of additional contacts remain unverified.

### Build 235 explosion projection and slow frames

particleGfx dispatches particleExplosionGfx at 0x2a1c74. Its six
inclusive comparisons at 0x29d684 through 0x29d6dc reject centers
outside the clip volume. The Xbox explosion path previously allowed
centers outside the left, right, top and bottom planes, even when
the resulting quad covered most of a view. Shared preparation now
rejects whole spans outside those planes. The NV2A program tests each
remaining center per camera before expanding its corners.

The original uses W for center position and signed clip Z for radius
at 0x29d7a8. The native explosion now selects that divisor and keeps
the original integer half-width for height. Explosion alpha remains
independent of depth. The existing near-zero divisor guard remains.

worstDisplay includes submitted smoke and explosion quads across views.
The counts include shader-rejected samples and cannot measure pixel
coverage or separate queued work. The three build 218 Story misses
remain unexplained. No frame time recovery is claimed.

Both Xbox builds compiled. The offline projection model covered 1,536
center coordinates, including equalities and negative depth. Inspect
close explosions, screen edges and split views at both sizes on hardware.
The build 211 timing table remains historical evidence only.

### Build 234 save recovery and overwrite confirmation

Previously, a failed open was indistinguishable from an empty slot.
MapMaker could also offer a new save over unreadable data without
confirmation. Campaign settings, Sign On and MapMaker now distinguish
missing paths from other open errors. An I/O error protects both copies
against writes. A valid copy can still be read. A checksum failure
alone permits recovery from a valid sibling. If neither existing copy
validates, both stay protected. Sign On also refuses to overwrite an
older bank after an unsuccessful reload of a newer in-memory generation.

MapMaker checks occupancy again before saving. If the slot appeared
or disappeared since browsing, the player can choose another slot.
The test covers occupancy changes, not replacement by another valid
map in an already occupied slot. No file format or save path changed.

Both Xbox builds compiled the write eligibility checks. Verified the
diagnostic strings in both images and the manual package contents.
Fresh storage, partial writes, recovery, permissions and persistence
through physical reset still need isolated Xbox verification.

### Build 233 title inactivity and recording exit

joyUpdatePorts at 0x203030 compacts attached controllers in port order.
demoplaybackTick at 0x240eb0 reads held buttons on the first logical
controller. replayTick at 0x202dbc checks only bits 0x950. The Xbox
mapping is Start, Back, A and Y. The first attached controller can
cancel playback before loading, during either load poll or in play.
Stick movement and unrelated buttons no longer end a recording.
The demo summary reports the physical exit port mask.

The Xbox title accepts a player count command from any connected port.
A valid horizontal move or confirmation takes precedence over the
timeout on that frame. Held buttons on the first controller reset the
idle timer. Compile-time checks cover all connection masks, full stick
deflection and each button on each port. Physical hotplug, return to
title and the absence of accidental sign-on still need verification.

### Build 232 hardware test exit paths

The benchmark's successful completion already waited for XBDM. A reset
chord during the wait could still request the retail dashboard, and an
initialization failure could return to the runtime before the wait.
All normal test XBE exits now wait for the host. The wait uses a timed
sleep and advances the stall observer without requiring working video
or controllers. Timesplitters.log distinguishes an early failure or
reset request from completed measurements. Only the manual build keeps
the ordinary dashboard request for the physical reset chord.

Both Xbox builds linked and the exit log markers were checked separately
in each executable. The host still needs to issue the warm reboot and
confirm the debug shell as described under build 225. This change does
not restore an unreachable monitor or handle a hardware lockup. A
physical return to the debug shell remains unverified.

### Build 231 interrupted enemy sight

aiTickBefore clears visibility on a failed trace. The writes at
0x2babbc, 0x2bafe4 and 0x2bb040 clear the reaction clock only when
it already exceeds one second. This is the age of the clock used
for shot requests, not a new timer starting when cover is reached.
enemyTick subsequently adds elapsed time. attack skips the reaction
roll when visibility is absent at 0x2c19a8.

For ordinary attacks on a retained target, preserve the request
through blocked sight, apply that clock check and suppress fire and
reaction draws until sight returns. The offscreen report counts
obscured updates and clock resets. The native visibility test includes
the facing check. Exact equivalence to the original trace, target
switches and intervals without a destination remain open. A change
of target still clears both clock and request. Scripted wall and
guard routines retain their own visibility handling.

### Build 230 reaction timing after enemy shots

enemyTick advances the clock at 0x2bb53c. Both attack and
enemyAttackObject use that clock to request fire. gunChrFire passes
source 2 at 0x28f9b0 and 0x28ff70. gunFire skips the reset for sources
3 and 4 only, so 0x290760 clears this clock on an ordinary volley.

Restart the native clock on either hand's actual release. A failed
clearance check or direct hidden damage leaves it running. The scripted
cover counts and the two hand timers stay independent. reactionResets
counts volleys that clear a nonzero clock. The earlier port let the
clock run continuously against the same visible target, which allowed
new requests as soon as the preceding request cleared.

During idle playback, ordinary enemy firing decisions now use the
original recorded update span. The player and active projectile paths
still advance every simulation tick. Exact hand timing across long
spans, movement-dependent burst requests, reacquisition after brief
occlusion and the impact on Story survival remain unverified.

### Build 229 enemy firing during turns and blends

setAnim stores blend duration alongside the incoming clip at 0x2151c0.
calMatrices promotes the incoming clip at 0x212f30 and clears duration
at 0x212f6c. enemyGunUpdate at 0x2c0048 requires zero duration before
either hand can fire. Native actors now hold requests while the incoming
layer exists. The npcFire report counts these waits under blendWait.

rotateChr measures horizontal target bearing from actor positions at
0x2bc660 through 0x2bc714. The comparison at 0x2c0090 uses 10 degrees.
The second limit at 0x3a9d08 is 45 degrees and requires clip 477 or 478.
The native check uses the actor's current facing and the target base.
Both limits are strict. The report counts rejected bearings under
bearingWait. The unseen Arcade pair and separate Splitter release
path still bypass these checks. Player firing is unchanged.

The original also has scripted facing overrides. Their exact timing,
the order of rotation relative to shot release, enemy accuracy and
Story playback survival need verification. The earlier hardware 218
recording ended after 675 ticks. No new runtime result is available.

### Build 228 recorded vent timing

replayTick stores the recorded elapsed ticks at 0x202e58. The idle vent
test at 0x2ac55c uses one draw modulo (2040 / elapsed) per update.
Only the first tick of an expanded recording span now performs this
test. Live play still tests once per simulation tick. Active smoke
continues to advance on every tick. The vent log counts skipped idle
checks under continuations.

All seven converted recordings contain 3,600 updates spanning one to
five ticks each. On level 14 the opening five ticks allow two idle
checks across both sites. Build 227 allowed ten if both stayed idle.
The table below assumes the original two checks. One additional draw
remains unexplained in that first Story interval. Playback drift,
survival and visible smoke still need hardware verification.

### Build 227 authored smoke vents and startup order

Reconvert the levels and install levels/vents.xfx with the XBE. The
installer reads the effect table at setup offsets 0x60 and 0x64. The
supplied disc has two type-zero emitters in each version of level 14.
All existing level outputs remained byte-identical after reconversion.

cpuMain calls lvRestartAfter before lvLevelSetup. Local character speed
rolls now precede pickup phases. The effect loop at 0x229774 follows
pickups and precedes player positioning and enemySetup. Both emitters
take a phase draw at 0x2a9b60. The five Easy Story demos now match the
predicted initial draw counts from the supplied seed and authored data.

| Level | Initial draw | First interval draws outside fixed spawns and idle vent checks |
|---|---:|---:|
| 14 | 98 | 1 |
| 23 | 146 | 5 |
| 2 | 103 | 11 |
| 5 | 86 | 2 |
| 27 | 45 | 6 |

Build 227 checked an idle emitter once per expanded tick.
On activation, cues 13 and 10 use a 40-unit range. The two-second
emission curve feeds stream definition 8 into the shared smoke pool.
Each puff lives four seconds. The vent report counts checks, activations,
emissions and per-view submissions. Exact rounding, particle lifetime at
the boundary, screen appearance and sound remain unverified.

Both Xbox builds linked. Offline checks covered source dispatch, initial
draw counts, emitter positions, split-screen rates and the 111-file
manual package. No console run. Verify actual random checkpoints,
guard decisions and demo survival. Matching initial counts alone does
not establish the original route or explain the early death.

### Build 226 Story times and active cheats

The build 224 Story capture shows the selected Easy time picking up the
difficulty pulse. story_pageDraw at 0x23bdac and 0x23bdb8 uses a fixed
0x407f7f80 face for every time, including an empty record. The mission
title now uses the standard heading tint. Selection still pulses on the
difficulty label. The alternate text palette remains unverified.

pagebackgroundGfx at 0x23094c through 0x230a44 checks the mode's active
cheats and centers string 407 at (529, 26). Show CHEATS ON independently
of the X button hint in level setup, options, weapon and bot sets and
the cheats list. Character selection bypasses this warning. The menuCheats
record logs visible mask changes for comparison with the match rules.

Both Xbox targets linked. Checked the original color, label and positioning
instructions and verified 110 staged files. No hardware run. Check warning
visibility when switching modes, cancelling or disabling the last cheat,
and inspect the Story times at both output sizes.

### Build 225 menu audio during diagnostic captures

Build 224 saved each 640 by 480 frame with 480 synchronous row writes.
DirectSound service on the title thread could not run inside that loop.
Six 32 KiB stereo packets at 44.1 kHz cover about 1.11 seconds when full.
The earlier log does not place any of the three underruns at a specific write.

The capture path now services the mixer between groups of at most 32 KiB.
Contiguous surfaces take 20 groups at 480p or 60 at 720p. Padded surfaces
omit padding on every row. Capture uses the submitted surface directly.
The menu record reports elapsed capture time and starvation counts on
either side. The front audio summary adds peak read time and the first
starved packet. A single blocking write can still delay service.

Both Xbox builds linked. The manual package passed installer validation.
The measurement marker and wait for a host warm reboot are confined to
the benchmark. Finish a hardware test from the host with
`python src/xbox/tools/finish_hardware_test.py HOST after-test` and require
verified XShell and XBDM before another launch. No console run yet for
this build. Check actual sound, timing, saved pixels and debug return.

### Build 224 hardware evidence for the menu path

A private diagnostic supplied pad samples on port 3 inside the game.
It used the ordinary menu and match logic with isolated save paths.
The executable bypassed physical polling and held after teardown.
The test cannot verify USB detection, physical controls or reset.
XBDM was unreachable at test end. No warm reboot was delivered.

Inspected eleven native 640 by 480 frames in order. The boot notice
and title with 1up selected led to Sign On and the keyboard with A
entered. The game type page highlighted Arcade. Moving up selected
Story and brought up 1935 Tomb on Easy. Captain Ash appeared in the
character preview, then Ready with a separate Start Game prompt.
A fresh confirmation showed Loading. Gameplay showed the Tomb
courtyard, health bar, Mauser Pistol pickup and 14 rounds with 30 in
reserve. The paused view retained that scene under the darkened panel
with Start Resume. These stills do not establish transition timing,
external output colors or recoil and flash duration.

Both isolated bank checksums passed. Generation 1 contained name A
with no character preference. Generation 2 retained A and character
12. Restart, reloading and results persistence remain untested.

The game recorded one shot. Pause at tick 147 advanced zero ticks.
Across 147 distinct gameplay frames and 146 intervals the measured
rate was 59.940 FPS, mean 16.683 ms, worst 16.687 ms, zero floor
violations. Including capture and pause gave 39.719 FPS and two
intervals above 33.333 ms. The longest ended at the first pause
frame after synchronous gameplay capture. This short run establishes
neither sustained performance nor the four-player or 720p targets.

The menu stream reported three starvation events during the run with
synchronous image writes. Their cause and audible effect are unknown.
Gameplay reported zero starvation, device errors and missed cues.
The Story spawn counter on level 23 was 144 as predicted. This run
did not play the level 14 recording or check its early death.

## Earlier findings and acceptance checks

These rows record the initial audit. Later build entries supersede
the implementation notes. The acceptance checks remain open.

| Area | Evidence and current gap | Acceptance check |
|---|---|---|
| Startup and menus | Build 30 implements player count, individual sign-on and game type before setup. Build 34 adds original front-end textures, animated logo layers and music. Build 59 restores the name keyboard. Setup lists remain interim. Build 35 adds the original loading artwork and goes directly to player count on the title. Build 46 adds View Statistics. Build 47 adds Audio / Video Options. Build 54 adds View Credits. Build 55 separates Story difficulty and character selection. Build 66 adds title recordings. Playback fidelity, full transitions and animated previews remain open. | Follow original boot, profile selection, player join, mode selection and setup through launch and return, including cancellation, backgrounds and sound. |
| Accidental launch | The setup loop accepted Start on any row. Build 27 removed that shortcut. The exact sequence encountered on hardware is unknown. | Repeated Start presses and controller reconnects must never bypass setup. |
| Dashboard reset | Build 27 checks both triggers, Back and Black on one physical controller before remapping. The title unwinds before requesting the dashboard. | Check from title, setup, gameplay and pause, including split inputs across controllers. Verify dashboard arrival and retained progress. |
| Controls | Build 29 uses the playerprefsNew defaults, independent sight axes, original analog quantization, weapon ordering and per-weapon zoom. Build 30 adds named profiles, three control layouts, inversion and aim/crouch toggles. Build 36 adds custom mappings, lookahead and pickup policy. Controller and save validation remain open. | Compare every action, stick direction, dead zone, inversion, toggle, controller assignment and persisted profile with the original. |
| Weapon motion | Build 28 imports seven coefficients per fire mode and applies per-hand motion from playerFireShots and gunUpdateParts. Build 31 separates the silent equip fill from reload motion and firing lockout. The original also transfers ammunition at reload start. Runtime verification remains open. | Compare shot onset, return, alternating hands, muzzle timing, reload parts and sounds, aiming and switching at the same simulation ticks. |
| Pause and progression | Build 33 adds player-specific pause tabs, preference editing and explicit end-game confirmation. Build 44 shares the rankings between pause and final results. Award, preference and full statistics pages remain open. | Verify each mode, pause actions, score, unlocks, save and reload, mission transitions and return to menus. |
| Rendering and sound | Earlier captures and DirectSound counters cover a short scripted match. External audio, ordinary controller use and full scene fidelity remain unverified. | Check actual pictures and sound through normal play. Measure displayed intervals at 480p and 720p in busy four-player Tomb with six bots. |

## Sign-on scope in build 30

The native flow follows nplayers_pageTick, signon_pageTick, signonplr_pageTick
and gametype_pageTick. The starting controller owns player one. The remaining
seats use connected ports in order. Each player selects an existing name or
creates one. White edits preferences, X requests deletion and Y backs out.
Confirming the last sign-on opens game type selection. The current Arcade launch rule is documented above. Check simultaneous selections, disconnects and held buttons.

The Xbox adaptation loads up to 16 names automatically from two alternating
files in the title save folder. It has no removable storage picker. Names use
a limited keyboard. Story and challenge progress remain shared. Per-player
statistics and the original save prompts are outstanding. None of this flow
has been exercised in a running game yet.

## Reload scope in build 31

The original gunCreatePlayerGun calls gunReloadCore on equip. During play,
gunReload transfers ammunition before gunUpdate lowers and raises the gun.
The native player path now uses the same order, a 0.35 second motion each
way (0.32 for the launcher), and separate six-stage break-action motion.
Reserve-fed weapons cycle after a shot. The effects bank contains the
change, launcher reload and shotgun closing cues. Check their timing by ear.
The actions log tracks cycles, break-action starts and completed reloads.

The visible barrel hinge, spent shells and cartridge ejection remain open.
Existing NPC reload behavior is unchanged.

## Paired weapons in build 32

The original gunTick updates the right gun before the left. gunUpdate
chooses the hand with the longer time since firing, preferring the right
on ties, and checks half the primary firing interval against the other
hand. hudGfx calls hudAmmoGfx for both visible hands. All eight paired
choices use matching weapon models and consume one round per shot.

Local players now have separate magazines, reload timers, recoil and
flash flags. Both ammo panels show the shared reserve. Taking a bag
stows the left gun and returns its rounds to reserve. The actions log
includes leftShots and leftReloads. Check partial magazines, last rounds,
weapon switches, bag pickup and delivery, pause and split-screen HUD
placement during the integrated pass. These behaviors remain unverified.

## Pause and story text in build 33

Start pauses simulation, effects and music. Each player can change tabs
independently with Left and Right. The initiating player can resume with
Start, and another seat can resume if the initiator disconnects. Back on
the Pause tab resumes for the initiator. End Game needs A, selection of
Confirm instead of the initial Cancel, and another A. The reset chord
remains handled before the menu reads input. Setup edits the signed-in
player's controls and saves them without changing their controller port.
A separate audio buffer plays the pause and tab cues while gameplay stops.

The converter includes the two objective lines for each Story mission.
All nine were compared with the supplied StoryGetBriefing mapping and text.
Scores currently show local participants only. Statistics cover kills and
losses. Challenge shows the title and target. Full page contents, original
visual layout, input timing, pause ownership, save behavior, sound and
reconnects still need comparison during the integrated pass.

## Front-end presentation in build 34

The converted front.xfe file carries the scene 102 tune and twenty logo
tracks from the supplied game. The native front end uses two animated
background grids, three logo layers and two foreground halves. Timing is
based on display refreshes. The title opening uses a continuous approximation
to the original tick-based expansion. Flares, the complete boot sequence,
page transitions and menu layout still need work.

The native mixer streams the original menu music at half gain and plays
navigation, select and back cues. The front log records cue requests,
failures, packet returns, starvation and peaks. Sound selection currently
follows button edges, so invalid choices and special pages need review.
The stream stops and the menu sample bank is released before gameplay.
The original layer records, textures, music and cue files were checked
offline. Visual appearance, timing, sound and transitions remain unverified.

## Startup and navigation in build 35

The supplied loadingPreload and loadingGfx use three horizontal artwork
strips and half-size font 1 for the disc notice. The installer supplies
the original five lines including spacing and validates the required
textures. The loading screen stays visible for at least ten refreshes
before music initializes. Actual display time depends on disk access.

The original nplayers_pageTick runs on the animated title. Its choices
become active at the 2.3-second frontfxFinished threshold. The Xbox path
accepts Start or A to confirm an available count and assigns that pad to
player one. The separate press-start page has been removed. Back from
sign-on returns to the count. Menu navigation combines the left stick
and D-pad, with independent thirteen-tick repeats for each direction.
Check timing, visibility of disabled choices, non-contiguous controller
ports and control ownership on a real run. Demo playback remains open.

## Custom controls in build 36

White on a sign-on and Setup Controls during pause open the same editor.
Custom exposes separate Run, Turn, Side step and Look assignments for
normal and aimed movement. Ten actions can each use any of fourteen
buttons, including both stick clicks. Start and Back remain menu controls.
The physical reset chord is checked before all bindings. Accept Changes
stores the draft. Back discards it. Switching to a preset retains custom
values for later use.

New profiles start with Custom, auto lookahead on and Weapon Change set
to Best, following playerprefsNew. The pickup policy is reapplied on
respawn. The reader accepts both the original 332-byte profile bank and
the expanded 652-byte bank. Old profiles keep their names, presets and
toggles. The next save writes the new format to the alternate slot.
The controls log records axis selectors in Run, Turn, Side step, Look
order and button masks in hexadecimal. Check split-screen editing, save
and reload, pickup policy and actual input response in the integrated run.
Full preferences presentation remains open.

## Auto aim in build 38

The original playerAutoAimTick advances a shared player and target cursor
every fourth tick. The native version makes at most one background sight
query on that schedule, using mask 120. It skips teammates in team games.
As in playerTick, the highest eligible alignment above 0.98 wins. Manual
aim and weapon choices 6 and 17 bypass assistance. Shots retain weapon
spread and collision. Respawning clears the old visibility entries.

The native sight ranks from the shooter's posed head to the target's
head (channel 11) minus 0.2 world units. Visibility and shot direction use
the view eye. Verify the joint mapping and the difference between eye and
muzzle origins at close range and while crouched. Check the sight motion,
team exclusions, weapon switching, occlusion and manual aim on all views.
The autoAim log counts visibility checks, blocks, tracking ticks and shots.
Profiles default to Auto Aim on. The 700-byte bank reads all three older
layouts. Verify preference changes and save migration in the player path.

## Controller feedback in build 37

The editor stores Vibration and Vibration Mode independently for each
player. Both older bank formats load with Fire & Hit enabled. The new
bank occupies 684 bytes. Check migration and saving on the integrated run.

The converter reads the motor impulse and decay at offsets 128 and 132
of each fire mode. The native simulation combines both hands on the
right motor and applies propDamage and playerTick response on the left.
The driver receives one combined request per active port per displayed
frame. Check pause, end of match, death, reset, unplug and reconnect
with real pads. Landing and special weapon pulses remain unverified.
The emulator alone cannot establish physical motor response.

## Manual sight and firing direction in build 39

The original menuGfx draws four green bars during manual aim. The HUD
uses the same inclusive endpoints and rounded 80 percent travel in each
view. The playerTick firing vector follows the smoothed sight even during
hip fire. The native vector now uses the lens tangents, view dimensions
and output aspect. Spread stays on the camera axes. Auto aim projects
the target back onto the same plane while retaining its direct shot.

An offline calculation checked the unscattered ray against the projected
sight for 13,500 combinations of player view, resolution, zoom, camera
orientation and stick position. The largest sampled difference after HUD
rounding was 0.4 logical units per axis. This calculation did not run the
game. Check the sight color, motion, clipping, trigger release, pause,
recoil and actual impacts in every layout. The autoAim log now includes
manual sight shots and the number of views prepared with the sight.

## Character selection in build 40

Arcade setup now leads to individual selection panels. Each signed-in
player selects a character and, for Capture the Bag and KnockOut, one
of the enabled teams. Escort and Last Stand keep players on team 1.
Back reverses the current selection step. When everyone is ready, a
separate press of A by player one starts the match. The seat log records
the port, character and team handed to the roster. Story uses the mission
pair and displays the lead by name. Challenge retains its assigned cast.

The installer preserves the 64-entry fxSelectCharRight order and converts
chrPlayable and unlockedEx conditions. Six characters start available,
12 depend on groups of solo missions, 32 on individual solo results and
14 on challenges. Timed awards use the specified difficulty. Untimed
clears accept harder settings. The 716-byte profile bank remembers the
last confirmed character and accepts all four earlier layouts.

The panels still need original animated previews and transitions. Verify the unlock
boundaries, controller ownership, cancellation and team exclusions, saved
selection and actual spawned models through ordinary play.

## Bot setup in build 41

Setup Bots opens a draft with ten slots. Eight preset sets use the original
botsetInit roster and botsetAvail conditions. Three custom lineups use
chrAvail, including the five bonus challenges that differ from human
unlocks. Left and Right change values. X copies a field across slots.
White clears a custom character. On a custom slot, A enters or leaves
move mode. Y exits move mode or cancels the draft. Accept Changes saves the
selected set, custom characters and shared team, skill and enabled fields.
Fresh saves use six active slots with alternating teams and middle skill.
These defaults are an Xbox adaptation pending comparison.

The campaign record now occupies 404 bytes. The reader retains the two
earlier layouts and their checksums. Verify migration, both alternating
save slots and persistence after reboot. Setup still uses text panels.
Animated presentation remains open.

Capture the Bag and KnockOut use separate player and bot team starts for
each arena. Escort requires an active defender and attacker. The first
defending bot follows the route. Story, Last Stand, Challenge and the
measurement harness retain their dedicated rosters. Check actual bot
models, teams, skill response, spawns and objective behavior against
the bot lines in Timesplitters.log during integrated play.

## Arcade weapon sets in build 42

Setup Weapons selects one of the nine presets or a custom list. Left and
Right browse the available weapons. A appends to the first empty slot and
White removes the last entry. Repeats and empty slots are intentional.
The Brick and its preset require challenge 4-C. New saves select preset 1
and retain the port's armed start until the player changes it.

The active set determines gun pickups, ammo boxes and the first weapon
when Always start with gun is enabled. An empty first slot falls back to
the pistol for an armed start. Story, Challenge, Last Stand and scripted
measurement retain their own equipment paths. The campaign record is
412 bytes and accepts all three earlier formats.

Compare the weapons log with actual spawns, pickups and respawns. Check
custom sets, unlocks, audio and save migration in the integrated run.

## Unarmed attacks in build 43

The previous action and foreground paths returned without processing an
unarmed attack. Either mapped trigger now plays swipe 465 or 503 at 1.1x
with cue 171 or 172. Holding repeats on completion. As in gunUpdate, the
right hand sweeps from the head at 2.5 times reach between 20% and 50%
of the clip. The nearest character takes 0.5 damage or 0.8 from behind
before damage rules. A defense base takes 0.4. A contact triggers mines
within 0.25 units. The punch log counts swings and damaging character hits.

The native renderer uses the shared upper-body pose and draws the right
arm from the head instead of animating a second character. All 64 playable
rigs have head and hand channels and right-arm geometry. Check framing,
movement blending, effect timing, obstructions, repeat and split-screen
lighting during play. Defense bases use the current reach segment only.
General breakable prop contact and exact parity with propSwipeTest remain
open. No runtime or performance result is available for this build.

## Results and standings in build 44

The previous play loop returned straight to configuration after the last
effects drained. The ordinary build now saves once, freezes the level clock
and displays results over each player's view. The harness skips this flow.
Pause and results share team and individual standings, including bots and
BagTag possession time. Up and Down page through the list. Left and Right
change tabs independently on each controller.

The Restart and Quit actions follow story_pageTick, challenge_pageTick,
scores_pageTick and tickRetryQuit. Player one can restart a failed Story,
Challenge, Escort or Last Stand with A. Y quits to setup. Other results
return to setup with A. A restart releases the old session before loading
the same match settings. The controller must first release the action
buttons. The results log records the completion tick, record change,
save error and standings counts.

Compare the native panels with drawStoryCompleted, drawStoryNotCompleted,
challenge_pageGfx, drawEscortCompleted, drawLastStand and drawRankingsTable.
The panels reuse pause styling. Full award and statistic calculations,
end-of-match audio, transitions and exact layout remain open. Verify
unplugging, simultaneous input, split-screen legibility, score ordering,
save failures, repeat attempts and level teardown in the integrated pass.

## Match statistics and awards in build 45

The previous pause and results statistics showed kills and losses only.
Both now share three pages. Up and Down cycle the pages. StatsKillMade
uses a twenty-entry history per life with a three-second window and a
separate spree based on gaps under two seconds. The native counters
advance on simulation events, including individual pellets. The alternate
rocket attack previously emitted one projectile. The original
playerFireShots emits three for kind 9 and six for kind 4.

Accuracy counts direct character hits up to the number fired. Body regions
follow StatsBodyPartHit. Favorite weapon uses active time, including
unarmed time during a swing. Results include the award page. The current
StatsCalcMedals implementation covers 13 of 48 candidate indices
(0 through 7, 9 through 11, 33 and 43). It uses a one-minute gate, three
slots, 24 attempts per slot and no repeated awards across players.
Unimplemented candidates remain in the draw and cannot win. See the
stats and awards log entries for each local player.

The other 35 candidates, lifetime totals, certain special hit sources,
friendly fire and suicide accounting, exact spree behavior after long
gaps, original formatting and random sequence parity still need review.
Check timing, rocket spread and damage, aim, sound, awards, statistics
after death and restart, and the cost of multiple flying rockets during
integrated play. No gameplay verification has taken place for this build.

## Lifetime statistics in build 46

View Statistics opens from the game-type menu after sign-on. Each signed-in
seat can use Left and Right to change between Overall, Story, Arcade and
Challenge and Up and Down for the five data pages. Player one returns with Y.
The profile holds three sets of totals. Overall combines counts before
computing percentages, unions distinct awards and keeps the best streaks.
This follows gameStatusUpdated, StatsAddToLife and StatsGetOverallLifestats.
The display uses the existing split-screen panels. The original layout,
decapitations and TimeSplitters dispatched remain open.

One call after a normal completed round records all signed-in seats before
the results loop accepts input. Waiting, changing tabs and pressing Restart
do not record another copy. The harness and manual abort bypass this step.
Character counts use the actual match casting. Distance uses the change in
3D position while alive. Projectile and crossing glass breaks now identify
their source. Award index 15 adds Vandalism Award for at least 20 panes and
a panes-to-shots ratio of at least 4 percent. Coverage is 14 of 48 rules.

The 25,868-byte TSN6 player bank keeps the existing 16 profile slots, followed
by three 524-byte records per slot. The reader supports all five earlier
versions. Their histories start empty. Deleting a profile clears its history.
Saves alternate generations and failed writes retain the previous slot.
Check the lifetime log, sign-on migration, display fit, deletion and reuse,
failed writes, restart, profile order and reload after reboot during play.
No live save files have been used to verify these changes.

## Audio / Video Options in build 47

The six menu records at 0x353c18 select music, music volume, sound,
sound volume, horizontal Screen Adjust and Exit. Volume runs from 0 to
16 with a default of 16. Muting a source skips its slider and retains
its setting. The front end keeps its track running for live preview at
half the gameplay gain. Muted gameplay skips music streaming or sample
loading independently. Muting sound also silences pause and menu cues.
The unused four-channel string has no entry in this menu.

Screen Adjust uses the original range of -64 to +64 logical pixels.
X centers the picture. The native guide and center shortcut are adaptations.
Viewport constants, clips, depth clears, streaks, HUD and radar shift at
the output boundary. The logical cameras and physical video timings stay
fixed. Exit or Back stores settings in the 420-byte TSS5 campaign record.
The four prior formats default to centered output with audio enabled.
The AV log includes levels, logical offset, output pixels and storage status.

Verify audible preview, muting, four-player spatial sound, persistence,
edge clipping and HUD alignment at both resolutions in the integrated
pass. Exact calibration artwork and original analog output alignment
have not been verified.

## Arcade options in build 48

The previous setup assigned every Arcade mode ten minutes and ten
points. The new Options page follows gameoptionsMake, getGameModeOptions,
storeGameModeOptions, arcadeoptions_pageTick and frontmpgStartGame.
BagTag starts at five minutes. Capture the Bag and KnockOut start at
ten points. Deathmatch starts at twenty points with kills minus losses.
Escort and Last Stand have no generic timer or score target. Zero disables
a limit. Optional team play now affects character selection, validation,
starts, bot assignments, scoring and standings. Team damage defaults on.
The manual setup and the measurement route have separate limits.

BagTag uses gunRightHandAble's carrier restriction for both players and
bots. Character selection offers seven handicap levels when enabled.
The incoming damage factors follow propDamage's table at 0x35df10 and
exclude head contacts and explosive types 8 through 18. TSN7 appends
per-profile handicap choices to the sign-on bank. TSN6 records retain
their statistics and default to Normal after checksum validation.
The rules and seat log records include flags, team mask, limits and
handicap indices.

Mode settings last for the current session. The starting weapon switch
also uses the existing weapon save. The native text layout, numeric
adjustment speed, option persistence, team starts, bag pickup and drop,
damage outcomes and profile migration still need integrated verification.
No performance gain is assumed for these behavior changes.

## First-person moving weapon parts in build 49

The native view model used a single rigid transform for all opaque parts.
playerFireShots also sets local Z travel for a separate part. gunUpdateParts
uses the part index at weapon offset 0x170, with the travel and decay at
fire-mode offsets 0x48 and 0x4c. The converter checks both triggers and
writes the values to XLVG. Fourteen choices use twelve moving models.
The installer checks each moving part is a separate opaque leaf.

Each hand now updates its part on simulation ticks, including the delayed
pump strokes on weapon 20. Only hands with visible travel submit separate
part ranges. The depth clear covers the translated bounds and the flash
keeps the original hand transform. The foreground log counts slidingHands.
Verify direction, travel, pump timing, lighting, paired shots and clipping
on screen. Rotating components, the break-action hinge and ejected cases
remain open. No speed or memory result is inferred from the cross-build.

## Weapon part rotation in build 50

The converter now reads the weapon root's attachment points from OB.PAK.
It follows gunUpdateParts for the spindle, its child assembly, the paired
slide followers and two lever stages. It follows updateShotgunReload for
the break-action barrel, using marker 3 and part 2. The 45-degree opening
and cubic close follow the existing hand reload clock. Each hand carries
its own shot rotation and recovery. The renderer transforms the affected
opaque ranges and their light directions around the exported pivots. It
includes those poses in the depth-clear bounds and keeps the flash separate.

All 30 exported levels share the checked motion records. Eleven weapon
choices use 15 pivots across seven distinct models. The foreground log
counts hands with visible rotation and open shotgun barrels. The catalog
grows by 2,904 bytes per loaded level. Verify the motion, direction, timing,
trigger changes, split-screen cost and clear bounds on screen. The hand
motion is still a native approximation. Ejected cases, visible cartridge
insertion and empty-magazine handling of moving parts remain open.

## Shotgun shells and empty triggers in build 51

gunReload creates two model 222 cartridges per break-action gun. The XLVI
catalog adds their mesh name, chamber markers 0 and 1 and the two ejection
velocity components from gunUpdate. Only maps with a selectable break-action
gun request this mesh. updateShotgunReload attaches the pair to the barrel,
releases them in state 11, clears them for state 14 and seats a fresh pair
in state 12. The native path takes a per-hand pose snapshot at release and
derives travel from elapsed simulation ticks. The foreground depth bounds
include the shells. Exact pose timing and occlusion still need visual review.

gunUpdate and gunPlayerFire distinguish a held dry trigger from automatic
reload or switch on release. Dry attempts now use cue 187 with the six-tick
minimum and the authored partial slide or lever position. No projectile or
flash is generated. Check trigger release, paired magazines, insufficient
alternate ammo, manual reload and the sound in play. The shells log counts
ejected and inserted pieces, submitted shell models and dry clicks.
Ordinary spent cases from fireCartridges are separate world objects and
remain open, as do the visual and performance checks at both resolutions.

## Spent cases in build 52

The XLVJ converter reads the four model keys from the cartridge table,
the origin and direction markers used by fireCartridges, the per-weapon
velocity scale and spread, and the cartridge ID for each trigger. Twenty
loadout choices covering thirteen weapons use the resulting records.
The new data adds 1,512 bytes to the loaded catalog. The match loads only
case meshes referenced by the selectable first-person weapons.

Local shots eject cases on firing, except for the pump action after shot
age 33 and the Colt Pistol's per-hand spent count at the reload midpoint.
The Colt uses its last shot position, as gunUpdate calls addCartridge
directly during reload. The separate break-action shell path is unchanged.

One ten-entry pool follows the original recycling order, 100-tick lifetime,
gravity, drag, spin and bounce. The native implementation follows room
portals, takes the shooter's foot height as its bounce plane and uses an
independent random stream for visual variation. Exact trajectories are
unverified. Poses and placement windows are shared across cameras.
The cases log records creation, recycling, bounces and scene submissions.
Check fast fire, hand changes, pump timing, Colt reloads after movement,
floor contact, lighting, visibility and busy split-screen frame costs.
No emulator or hardware evidence is available for this build.

## Arcade progression and reward notices in build 53

Earlier builds offered every standard arena immediately in conversion order.
The converter reads the Arcade list and resolves levelAvail and levelAvailSTORY
into native solo record requirements. Tomb, Chinese and Cyberden start open.
Finishing each of the first two groups of three missions opens that group's
three Story maps. Each solo Normal or Hard clear also opens a separate arena.
The map and mode selectors skip unavailable combinations. The Game Type menu
hides Challenge until a solo Spaceways clear.

Story and Challenge wins compare availability before and after recording the
result. New maps, bot sets, bots, characters, Challenge Mode and the Brick
queue for display on return to setup, including after retries. The availability
log reports totals and new rewards. Save errors remain on the results screen.
Notices use native text and a two-second timer with A to advance. Original
animation, precise button timing, cheats, credits and custom maps remain open.
Check notices, mode navigation, reconnect, retries, failed saves and reloads
during the integrated playthrough. Only the Xbox cross-build and offline
catalog checks have been performed.

Build 53 requires the XFE2 version of front.xfe, an XAR7 arcade directory and XLVJ level files.
XLVI lacks ordinary case records.
XLVH lacks the shotgun shell record.
XLVG lacks rotation pivots.
XLVF lacks moving parts. XLVE lacks motor coefficients. XLVC lacks recoil and XLVD
lacks the weapon cycle and zoom limits. Keep the executable and its converted levels together.

## View Credits in build 54

Game Type now offers View Credits before View Statistics after all three
final solo missions have clear records. The installer converts the original
creditsTextTick table into credits.xcr with 15 timed pages, 106 localized
lines, alignment, font, tint and vertical spacing. The blank opening page
runs over the animated tunnel. The credits use scene 105's music selection
and restore front-end music when leaving. The Xbox renderer uses the three
original textures on a native moving tube and applies the original timed
text wave. It uses an approximation for the tunnel motion, lighting and
texture transitions. Back, B, Y or Start returns to Game Type. Verify those
buttons, timing, tunnel appearance, text color, music, reconnect and return
behavior during the integrated playthrough. Automatic end-of-story credits
have not been established by this menu path.

XHF2 adds ITC Kabel metrics to the four earlier fonts. Reconvert levels
with this build for XHF2 and XCR1. Offline checks matched all credit text
against the supplied source data, checked resting line bounds and column
separation, and confirmed unchanged earlier font data. The manual Xbox
build and installer catalog checks passed. No runtime verification yet.

## Story selection and personal records in build 55

The generic setup screen used a single lead toggle and launched Story
without each player's character confirmation. The dedicated Story menu
now shows the mission and three difficulty records. Left and Right check
the immediately adjacent mission, including wraparound. Confirming the
mission highlights the highest available difficulty. Confirming an open
difficulty moves to the character panels.

Each profile can choose either member of the mission pair independently,
including the same choice in co-op. A previous choice within the pair is
restored. Otherwise the seats default to the first and second characters.
Arcade team, handicap and unlock settings do not limit these choices.
Each player confirms with A. Player one must press A again after everyone
is ready. Back cancels readiness. Player one can back out to difficulty.
The story-start log records level, difficulty and both choices.

The original story_pageDraw reads statsGetPlayer for solo times and
statsGet for co-op. Results and unlocks use shared campaign records.
TSN8 adds 27 solo times per profile to the alternating player files.
Older saves retain shared progress and begin with empty personal times
because the old data cannot identify which player earned each record.
Deleting a profile clears its times. The lifetime log reports the solo
best and whether the profile write succeeded.

The Xbox build and installer catalog checks passed. All nine mission names
and character pairs match the supplied game data. The panels still use
text in place of animated character stages. Verify the controller sequence,
cancellation, simultaneous inputs, reconnects, co-op choices, profile
migration, independent records, save failures and retries in the integrated
playthrough. No runtime results are available for this build.

## Native selection previews in build 56

Character panels now draw each seat's chosen model through the gameplay
Actor shader in an independent clipped view. The installer exports
selectChar and animTick's three motion references per character into
levels/preview.xpv. Reconvert levels for this build. The menu uses the
existing roster, mesh, motion and texture archives. Selection starts in
the standing clip, plays the action when ready and then loops the ending
clip. Missing endings use the standing clip. Cancelling readiness returns
to standing. Each seat owns its own timeline even for duplicate choices.

Only the current Story pair or selectable Arcade cast is loaded. Resource
ownership ends after the GPU drains on cancellation or menu exit. A load
failure is logged and keeps the character names and controls available.
The preview log records resident mesh, texture and motion bytes.

The converted data has 64 selectable models and 92 distinct motion payloads.
Offline checks covered draw shaders, rig hierarchies, clips and the three
allocation calculations. The full cast needs 12,687,152 bytes of payload
and alignment, the six starting characters 1,796,704 and the Tomb pair
532,032. These figures exclude directories, temporary memory, the rest of
the menu and system overhead. They do not establish console headroom.

The stage, accessories, acting sounds, flash, character-specific animation
branches and exact transitions still need work. Camera placement, lighting,
turn-in motion and panel layout are approximations. Check facing, feet,
framing, transparency, poses, sound, selection latency and repeated menu
entry for one through four players at both resolutions. Xbox cross-build
and installer checks passed. No runtime evidence yet.

## Character stage, selection sound and Challenge confirmation in build 57

The old Challenge start row went straight into the level. The new page
uses the first actor from the selected challenge, as challengechr_pageTick
does. It displays that character without cycling or saving a new profile
preference. A confirms the assignment. A fresh host press starts the match.
Back reverses confirmation before leaving the page.

All three modes now share the original frontend_stage mesh and its 16
textured draws. The camera looks toward the rear wall with the character
on the floor. Ready and unready trigger the per-seat white flash and black
shutter from fxSelectCharGfx, driven at 4.8 cycles per second. The title
uses cue 146 for this transition and 143 for match start. The start sample
has separate storage so level loading can release menu audio immediately.

Reconvert levels for XPV2. The converter reads the acting sound from each
character definition. A first confirmation per seat and character in a
selection visit starts its voice, when present. Each seat has an independent
one-shot buffer. Undoing readiness releases the binding and PCM. The front
log counts voice requests and audio failures.

Offline checks found all 27 assigned Challenge leads in the preview set,
47 distinct nonzero acting cues and a largest voice payload of 577,864 bytes.
Mesh, texture and clip allocation for the full cast including the stage is
12,785,456 bytes before voices, other menu allocations and system overhead.
The Xbox build and installer checks passed. No runtime verification yet.

Check stage facing and lighting, shutter coverage, action timing and audio
sync, repeated confirmation, simultaneous voices, transition playback and
cancellation. Accessory props, special animation branches, exact staging
and original Challenge list presentation remain open. The current voice
trigger approximates the original animation event with readiness.

## TSX-NATIVE-58 - Challenge selection, records and HUD

The selector shows the original briefing and signed-in player's best before
character confirmation. Left and right cycle available challenges. Passed
attempts update personal wins and the best value using the challenge's
comparison rule. Shared campaign progress continues to drive unlocks.
TSN9 keeps TSN8 profile data and starts personal Challenge records empty
because the old shared records cannot identify the player.

Reconvert challenges.xch with the installer for XCH2. It supplies rank
visibility and the objective counter for each challenge. The native HUD
uses the simulation clock and current heads, glass, barrels or bags lost.
Challenge results and Story times use the game's time units.

Cross-built the manual Xbox executable. Checked all 27 titles and briefings
against the original strings, text widths against converted font metrics,
rank and counter choices, and timed conditions. Only challenges.xch changed
in the converted level directory. Checked the TSN8 prefix and checksum
layout with synthetic bytes. This does not exercise actual save I/O.

Still unverified in play are navigation, original page appearance, HUD
placement and updates, outcomes, profile isolation, migration, reload and
unlock behavior. The original challenge_pageTick at 0x23c808 cycles
available entries with wraparound. It does not require a full-screen list.
No performance claim or console run.

## TSX-NATIVE-59 - Player name entry

The original signonplr_pageTick calls stringeditStart with a 30-character
limit, one line and a width of 174. The native editor uses the corresponding
font metrics, both 44-character layouts from the supplied game, and the
four wide bottom keys. Horizontal movement skips repeated cells. Vertical
movement retains the column. X erases and Y returns to the sign-on list.
The secondary atlas loads on menu re-entry as well as on the initial boot.

TSNA appends full names to the TSN9 save layout. Older names are copied
after validation. The 15-character legacy prefix remains in the control
profile. Selection and uniqueness use full names, and pause preference
edits are bound to a profile slot. Existing short scoreboard fields still
abbreviate long names.

Cross-built the manual Xbox executable. Compared the keyboard tables and
glyph bounds, modeled row wrapping and checked save offsets, checksum
coverage and two long names sharing a prefix with synthetic data. No
runtime checks yet. Verify cursor feedback, error text, audio, multi-seat
entry, persistence, deletion and returning from play on the ordinary path.

## TSX-NATIVE-60 - Arcade arena, mode and options flow

The original arcade_pageTick and arcadeoptions_pageTick place the arena
before mode-specific options. Left and right cycle unlocked standard maps.
Up and down select an offered mode in the original order. A opens options.
Weapons and bots now return to their originating options row. LastStand
has neither editor and is limited to one or two local players. Character
selection checks the roster first. Cancelling returns to options. Launch
still requires readiness and a separate confirmation by player one.

Reconvert arcade.xar for XAR8. The installer intersects spawn capabilities
with the authored mode mask. Bank no longer exposes KnockOut based on
spawn points alone. The manual Xbox build compiled. Offline checks covered
the converted masks, order and visible rows for all 18 standard maps and
one through four players, plus the options scroll bounds. Only the catalog
version and Bank mask changed in the converted level directory.

The native selector still uses generic menu artwork and a scrolling list.
MapMaker, custom map selection and cheats remain open. Check navigation,
return focus, saves, audio, team restrictions, launch and actual gameplay
on the ordinary path. No runtime or performance result yet.

## TSX-NATIVE-61 - Front-end headings, selectors and highlights

pagebackgroundGfx selects font 4 and draws the page name at (32,10)
over a horizontal fade. The menu now loads that font independently of
credit availability and uses nine original page headings. Sign-on and
statistics omit the heading in three- and four-seat layouts to keep the
top panels clear. Page changes are logged without recording player names.

The Story, Arcade and Challenge selectors use guiDrawImage IDs 20 and 21.
The installer validates the two 32 by 16 cursor textures. The native
renderer draws them at half height, using Story availability to control
direction. Horizontal selection gradients replace the generic opaque
panels on single-list and briefing pages.

The manual build compiled. Checked the converted sprites' alpha profiles,
heading strings and glyph bounds, menu row bounds and installer catalog.
Menu layout is still adapted. Verify colors, fades, highlight contrast,
text spacing, transitions and split-screen placement in actual output.
No game launch or performance measurement.

## TSX-NATIVE-62 - Unlockable Story and Arcade cheats

The installer reads all 15 original names, mode masks and time or Challenge
requirements into cheats.xct. Reconvert all XLVK levels for the alternate
firing cues. X opens the cheats menu from Story or Arcade setup after a
supported unlock. A toggles the selected effect. Y returns. The menu keeps
choices for this session and excludes conflicting head sizes, enemy weapons
and enemy casts. Challenge and measurement setups do not inherit them.

Thirteen choices are wired. Infinite Ammo preserves the stock check and
skips the player's shot debit. Gun Sounds changes both preload and playback.
Story substitutions apply to armed enemy choices and to fixed and wave
characters before model selection. The renderer scales the head and hands
once in the shared palette, adjusts bounding spheres and skips the ordinary
coarse pose rejection for altered actors. This keeps gameplay collision
and carried weapon sockets unchanged. Check that behavior against play.

Active cheats suppress Story unlocks and shared and individual best times.
Lifetime statistics still accumulate. Verify original statistics policy,
menu shortcut mapping, new unlock notices, retry and save behavior. Paintball
and All Heads Detachable are absent from the selector pending implementation.

The manual Xbox build compiled. Compared all 15 converted gates and titles
to the original data, checked the five replacement identities, and checked
all 64 alternate cues against the original weapons and installed audio bank
in each of 27 levels. No launch. Effects, animation, lighting, clipping,
audio, memory, achievement gates and frame times remain unverified in play.

## TSX-NATIVE-63 - Paintball

The native decal path now selects the two original white splat textures
only when Paintball is active. Room surfaces and intact glass share the
projectile color and scale rules. Fade updates preserve RGB. The ordinary
path retains its five glass marks and five surface marks. The installer
checks both texture keys. Timesplitters.log counts painted surface impacts
and surviving glass marks separately.

Cross-built the manual Xbox executable and compared the 17 projectile
entries, scale groups and texture names against the original data. Both
64 by 64 textures are in the converted pack. In-game projection, tint,
fading, glass break timing and overlap remain unverified. All Heads
Detachable still needs its separate prop and damage behavior.

## TSX-NATIVE-64 - Detachable head props

Reconvert levels for heads.xhd. The installer resolves chrGetChrHeadPropUse
and the separate default eligibility test in chrGetChrHeadProp. It checks
the referenced rigid meshes, including their opaque and transparent draws.
Only eligible NPC models from this match are requested. Story replacements
use the original character for eligibility and the new appearance for art.

Direct player head contacts on eligible NPCs spawn a separate lit prop at
the sampled joint, suppress repeat contacts, shrink the head on the body
and play cue 211. Respawn restores the body. A shared 16-slot pool follows
room transitions, simulates rebounds and fades over the last second of the
four-second lifetime. Fading now preserves authored transparent draws.
The pool size, contact response and spin are native approximations. The
oldest prop is recycled if all slots are occupied. Monitor [TS:heads].

Cross-built the manual Xbox executable. Checked 80 catalog entries, 66
distinct rigid meshes, 13 default permissions and the sound bank entry.
All 15 cheat switches now have native paths. Visibility, collision,
launch direction, audio timing, fades, scoring and performance still
need verification in the game. No emulator or console run.

## TSX-NATIVE-65 - Controller loss during a match

Previously a missing controller only incremented a counter during simulation.
The ordinary match now checks assigned seats before advancing the shared clock,
pauses audio and motors, and lists the missing logical ports on all views.
After all seats reconnect and release their buttons, a fresh Start from the
first missing player resumes gameplay. An existing pause instead returns to
the same owner's tabs and pending edits. Setup preserves its selected row.
Timesplitters.log records changes to the missing seat mask.

This is a native recovery policy. Exact original disconnect behavior and SDL
port numbering on reattachment remain unverified. Check one and multiple
disconnects, non-contiguous ports, held Start and fire, editor contents,
audio recovery, and unchanged game time across the interruption. Check the
reset chord independently. Offline checks cover the manual XBE and assets only.

## TSX-NATIVE-66 - Idle title recordings

nplayers_pageTick calls demoplaybackTick. The original countdown resets to
0x1518 on input, expires below zero and rotates through US recordings 1-7.
demoLoad and replayTick consume a 112-byte setup and 26-byte frames. The
installer expands all 25,200 records into 25,288 native ticks in demo1.xdm
through demo7.xdm. Install these alongside the matching manual executable.

Idle playback uses a separate session without signed-in players with default controls, the
five Story levels and two five-bot Arcade setups, and the user's AV levels.
The DEMO label uses original text 815. Physical input returns to the title
without results, retries, awards or progress writes. This deliberately accepts
any button or substantial stick movement, broader than replayTick's 0x950
exit mask. No scripted benchmark marker is involved. Timesplitters.log records
the playback duration, elapsed ticks and outcome.

Offline checks matched all spans, four axes, button transitions, level and
cast fields to the supplied recordings. This does not establish identical
routes. Original random-state checks do not apply to the native simulation.
The port uses a fixed initial seed, first Story actor and default bot skill.
Check routes for drift, stalls or early deaths, audio, the DEMO overlay,
physical dismissal, automatic return, seven-clip rotation and unchanged
records before accepting playback. No runtime verification yet.

## TSX-NATIVE-67 - Opening logo light effects

frontfxReset selects five flare textures. frontfxTick drives their positions
and opacity over the first 18, next 60 and final 120 ticks. frontfxGfx adds
these images over the logo. The previous title drew only the background and
logo. XFE3 now carries the five selected texture names, offsets, radii and
tints. Install the updated front.xfe with the executable. The menu stops the
opening when entering sign-on and keeps the settled logo on return.
frontfxPageIn and frontfxPageOut themselves contain no transition work.

Offline checks matched all five entries, the existing twenty logo layers
and the loading notice. The opening diagnostic records menu submissions
and timing gaps. Displayed light intensity, placement, timing relative to
music and menu transitions remain unverified. Compare the opening through
player count and return from sign-on at both resolutions.

## TSX-NATIVE-68 - Weapon switching

The previous action path immediately replaced both guns and could fire on
the selection tick. gunUpdate states 2 and 6 each use 0.35 seconds, 0.4
vertical travel and 60 degrees of pitch. State 3 returns magazine rounds
before replacement. State 5 prepares the new gun. The native simulation
now advances the two 21-tick motions per hand. Selection remains separate
from the displayed choice until exchange. Picking up a matching second gun
or stowing it for a bag preserves the right magazine and recoil. The HUD,
foreground, other players' carried models and sight use the equipped weapon.
Raise completion plays cue 137, cue 135 for weapon 25, or silence for 18.
Timesplitters.log includes lower, raise and trigger counts in [TS:draw].

The manual XBE compiled. Offline checks confirmed the source phase table,
motion constants and the two installed samples. Verify onset and return,
held fire, rapid cycling, changing during reload, first pickup, dual guns,
bag handling, shared ammo, aim and unequip to fists at both resolutions.
A full replacement waits for both reloads to finish together. Independent
timing with staggered paired reloads still needs comparison. Player-driven
weapon changes and their impact on demo routes remain unverified.

## TSX-NATIVE-69 - Independent hands during weapon changes

gunTick calls gunUpdate for the right hand and then the left. The original
compares each ready hand's current weapon with its own target. Build 68
waited for both reloads before lowering either gun. Each hand now finishes
its own reload, lowers, returns its magazine, exchanges and raises separately.
This includes a single remaining left gun when switching to fists and the
old and new guns overlapping during a staggered change. Shells, spent
cases, the ammo panels and other players' carried models use the individual
weapon IDs. The HUD has capacity for four distinct ammo values per player
plus score and rank. The [TS:draw] log adds staggeredTicks and mixedTicks.

The manual Xbox build compiled. Offline inspection confirmed all eight
paired choices have matching weapon IDs and magazine capacity. Verify
staggered reloads, pickup and bag changes, firing with the free hand,
round conservation, mixed-model occlusion and the two equip sounds. Only
mixed models clear the full player depth region before drawing both guns.
Measure that case at both resolutions. Runtime behavior is unverified.

## TSX-NATIVE-70 - Death view, attribution and respawn

playerTick at 0x2833c4 reads a new press through offset 0x24, the Activate
binding from playerSetControls. The port had hardwired Right Trigger.
Arcade respawn now follows the player's current preset or custom binding,
including edits from pause. Default Activate is A. Story and Last Stand
eligibility checks remain in place. Respawn clears the camera and gun bob.

playerDeathView tracks the attacker's position plus 1.5 vertical units and
uses a capped direction blend. After 24 ticks it checks visibility and can
search eight groups for a visible replacement in the forward direction.
Each local view now maintains independent tracking. playerDeathMessage
uses text 1141 and playerMessage sets a 180-tick lifetime. The native HUD
uses the signed-in name or character label and clears the line on respawn.
The death log records tracking, searches, notices and respawn requests.

The manual Xbox build compiled. Offline checks covered the source input
field, preset offsets, localized label, timeout and direction coefficients.
The camera keeps the last native eye position and uses the native collision
query. Exact eye height, target filtering, message placement, unnamed actors,
respawn timing and behavior with multiple dead players need runtime checks.

## Build 71 - multiplayer HUD messages

playerMessage and hudMessageDraw provide independent fixed and sliding
messages. Each local player now has both channels, with a 180-tick lifetime
and 30-tick slide transitions. Layout is cached per message and clipped
to the player's view. Timesplitters.log counts both channels.

gameLevelTick, gmDeathmatchTick and propDamage supply the clock, first kill
and score warnings. Bag Tag names the carrier to other players. Capture the
Bag distinguishes theft at base from picking up a dropped bag. Capture and
Knockout report pickups and scores to the carrier. Last Stand warns players
outside the zone and reports expiration. Death uses the fixed channel.

The manual XBE compiled. Offline checks matched 16 original labels against
source and 14 as literal XBE strings. No runtime verification. Last-kill
warnings follow the leading score and can miss another player tying for the
lead. Unknown names use Player or Bot. Bag recovery by a teammate remains
unimplemented. Verify simultaneous messages, timing, layout, clipping,
audio sync and memory headroom on all split layouts at both resolutions.

## Build 72 - Capture the Bag recovery and medals

pickupPropTick returns a dropped friendly bag on contact in mode 2 even
when the toucher cannot carry a second bag. Restore its original placement,
room membership and waypoint once, play cue 232 at the drop, and leave the
player's inventory and capture score alone. bagSecuredMessage awards stat
38 and sends labels 1151 and 1152 to teammates and the returning player.
Native bots can select a dropped friendly bag and abandon it on recovery.

StatsCalcMedals assigns Porter for four or more recoveries and Bag Man for
four or more deliveries. Recovery ties favor the first leader and scoring
ties favor the last. Session and award logs separate the two counts.

The manual build compiled. Offline checks matched the original recovery
conditions, cue, labels, stat IDs and medal thresholds. Bot target selection
uses the native objective distance rule. Exact bot strategy, drop physics,
simultaneous touches, delivery while defending, sound and medal presentation
still need verification. Neither the console nor XEMU was launched.

## Build 73 - carried objective HUD

hudPreload selects one icon by Story mission or by the active multiplayer
pickup models. The native level adds only that image to the resident overlay
list. hudBagIconGfx uses the carrier's view, bag team tint, panel stack and
half-height sprite. The HUD reserves room for all four panels and the icon.
Timesplitters.log counts planned bag views. This count cannot prove visibility.

The manual XBE compiled. Offline checks compared the icon names and both
selection tables to the original disc. The installer validates all nine
64 by 64 images in the texture pack. Native rendering uses fixed opacity
and neutral tint for unassigned teams. Verify fading, color, positioning,
split-screen clipping and memory use during actual play at both resolutions.

## Build 74 - damage feedback

propDamage adds 600 ticks per unit of post-armour damage, capped at 600.
hudTick decays the counter and holds the death effect. hudGfx changes the
health and armour bar opacity, tracks the peak and fades the previous health
segment. hudPainGfx uses blood.qpm on a 38-vertex strip. The native HUD
shares moving texture offsets between views, submits one strip per affected
view before its other HUD elements and records painViews. Respawn clears
the counter. Existing controller impact and weapon pulses remain separate.

The manual XBE compiled. Offline checks covered the packed texture size,
original constants and the ideal phase formula at 18 points over 600 ticks.
The native phase uses the simulation clock, avoiding accumulated float drift.
The dead state uses inactive local actors. Verify timing around transitions,
texture wrap, ring size, blending, health trails, controller feel and frame
cost with simultaneous hits at both output resolutions. No runtime check yet.

## Build 75 - MapMaker catalog and floor browser

The installer reads the ten revision 114 built-in maps from MISC.PAK,
the original title directory and all 21 tile definitions. maps.xmm contains
four rotations per tile, per-floor occupancy and exits, authored placement
coordinates, light colors and settings, item records, themes and music IDs.
The Xbox loads the shared shapes and one map at a time while browsing.
Select Game Type now includes MapMaker. Left and right select a map, up and
down switch floors and Back returns to game type selection. The menu uses
a native floor diagram with lighting colors and doorway markers. The log
records the selected map, tile and item counts, theme, music and floor range.

Offline comparison covered all ten names, 84 rotated shapes, 270 placements
and 362 item records. No occupied cells overlapped in any built-in layout.
The manual XBE compiled. Use the matching maps.xmm with this build.
The browser is read-only. Editing, item display, custom save and load,
theme geometry, navigation, collision, interactive preview and custom match
selection remain open. Menu position, artwork and input need runtime review.

## Build 76 - MapMaker tile editing and custom storage

The game type menu opens the template and custom map browser. A enters
the editor. Move with the left stick or D-pad and change floor with the
triggers. A picks up an existing tile or starts insertion in an empty cell.
White and Black cycle new shapes. X rotates, Black copies an existing
tile, A places and B cancels placement or deletes a tile under the cursor.
Start opens options with one undo, clear, save and return to the browser.
The authored maps remain read-only. Changes preserve attached items,
lighting and floor offsets. The placement check uses occupied cells on all
floors, the original horizontal bounds, the 5000-point budget and the
8188-byte map size limit. mmCheckGameModes determines the mode summary
from team starts, bases and bag markers after each edit.

The Xbox implementation uses ten numbered custom slots under the title
save directory. Save alternates between two generations and checks the
written records on readback. The Options menu asks before overwriting,
clearing or discarding. Timesplitters.log records the slot and result.
These storage and controller choices are native adaptations. Save names
are automatic. The editor uses a fixed overview and single-tile selection.

The manual build compiled with XMM2. Installer checks reproduced all ten
mode masks and all 21 costs from the disc. All templates fit the native
bounds. No interactive or save tests yet. Verify floor limits, rotation
anchors, clipping, controls, undo, interrupted writes and persistence.
Item and light editing, themes, music, multi-selection, zoom and pan,
3D preview, map assembly, navigation and custom match launch remain open.

## Build 77 - MapMaker items, color and map settings

mapitems.xmi carries the 20 item definitions, group limits, five tile set
names, 24 music choices and flag 16 placement points from the supplied
disc. The converter uses the first tile set's point file when another set
has no file for that tile. This fallback and the mapping of editor theme
indices to numbered pad files need comparison during playable assembly.
tile1_17.raw declares 144 links but has room for 143 records after its
76 points. The editor reads only the complete point array. Resolve that
discrepancy before using its links for navigation.

White opens item editing on the selected tile. Left and right change point,
up and down choose an item, A places or replaces it and White clears it.
The view rotates with the tile and follows the selected point's floor.
Copy and insertion check the original group limits. Deleting an item
compacts subsequent tile ranges. Mode flags follow the current items.
The right stick button opens RGB editing. Start > Map Settings changes
tile set and music. A change that loses an occupied point is rejected.
Changes participate in undo and custom saves. The log records item counts
and mode flags on editor exit.

The manual XBE compiled. Offline comparison checked all 1564 item points,
definitions, labels and tune IDs. Installer checks resolved all 362 placed
items. The editor uses a native overhead diagram and button navigation.
Lighting animations, item models, live music preview, theme geometry,
map descriptions, navigation, playable assembly and runtime checks remain.

## Build 78 - MapMaker navigation assembly

maproutes.xmr contains 72 distinct tile waypoint sets with indexed links,
doorway spans and the waypoint masks used by padAddTilePads. The first
tile set's tile 17 declares 144 links. There are 143 complete records,
followed by archive padding. Those records connect all 76 points. The
converter uses those links only. The identity of any omitted link is unknown.

The native builder rotates and translates each room, assigns distinct
waypoint groups, resolves item references and matches openings by direction,
position, floor and span. It joins opposing unsealed waypoints within 3.5
units, preserves directed links and emits native Waypoint and Connection
arrays with per-group exits. Start > Check Routes is an editor diagnostic.
Green indicates at least one reachable point in the tile from the first
start, or the first waypoint if no start exists. The log includes counts.
The diagnostic releases the graph before returning to editing.

The manual build compiled. An independent offline reconstruction matched
all 270 authored seal masks. Comparison covered 2316 points and 4565
recorded links. From the first start, eight built-in maps reached all
rooms and items. Commit reached 27/45 rooms and 27/72 items. Drop In
reached 1/4 rooms and 9/36 items. Preserve disconnected layouts and check
spawn behavior on each island. This analysis cannot prove runtime routes.
The game still needs to consume the graph together with assembled room
geometry, collision, spawn and item setup. No custom match was launched.

### Build 79 - MapMaker room and visibility assembly

Check Routes now compiles the active layout into the native room graph.
Navigation and room placement use one quarter-turn transform. Rooms retain
their local link ordering. Opposing doorway polygons share one portal, and
unpaired openings retain the exterior sentinel. Room bounds, portal vertices,
normals and static light positions rotate into world space. The light lookup
uses the fixed-level strip format and 300-source limit. Timesplitters.log
records assembled room, portal, join, seal and light counts.

Offline checks matched the installed graphs to all 105 converted tile
variants and checked 440 exterior openings against the door catalog. Across
the ten layouts in each of five themes, an independent layout reconstruction
found 318 pairs and 211 unpaired openings per theme, matching saved seal
counts. The installer now checks door bounds and normals, room mesh entries
and collision entry presence. The manual Xbox cross-build and install checks
passed. This does not verify execution on the console or in an emulator.

The editor discards this graph after validation. Custom gameplay still needs
to retain it, assemble collision and wall caps, place room meshes, apply
edited lighting and connect match setup, spawns and items. No new timing
or visual result is available.

### Build 80 - MapMaker collision assembly

The editor's Check Routes command also assembles the native floor and wall
trees. Each tile uses the room offsets from visibility assembly. Floor
polygons, sloped plane equations, wall endpoints and bounds share the
navigation transform. Door masks select authored wall segments during
assembly. The selected surfaces use the same query path as fixed levels.
Tile 7 in themes 2 and 4 has eight doorways and no wall with mask 128.
Every unpaired exterior opening therefore gets an inward-facing boundary
behind the authored walls. This is an added safeguard. Collision at those
edges needs gameplay verification. Visible closure geometry is separate.

Offline comparison matched 105 installed collision entries to the converter
output from the supplied disc (2483 floors and 6798 walls). Reconstructing
ten maps in all five themes checked plane heights for 9375 flat and 2710
sloped placements and wall orientation for 39068 retained segments. Seal
masks excluded 9734 segments. Installer validation and the Xbox cross-build
passed. Timesplitters.log has a mapcollision entry for counts and bytes.
The editor currently frees the trees after inspection. Custom match loading,
rendering, player movement and shot contacts remain unverified.

### Build 81 - Native MapMaker room rendering

Regenerate geometry.xms with this installer for custom play. The old archive
lacks native tile sections and seal tags. The installer checks all room
pools, glass groups and door mask coverage. The world loader accepts a map
and its routes, retains the assembled visibility and collision trees, and
places one native buffer per room at load time. Each placement rotates the
room, reflection coordinates, panes, section bounds and ambient lookup.
Open doors suppress corresponding seal draws during linking, ambient
queries and decal projection. If an entire opaque section disappears,
the room keeps portal clipping and submits its remaining runs together.
This trades section culling for simpler linking in those rooms. Memory and
frame costs on large layouts need measurement. The mapmesh log reports
room and hidden draw counts, geometry allocation and pane count.

The manual Xbox cross-build and installer validation passed offline. The
new geometry archive changed 228 tile rooms. The other 1892 entries were
byte-identical to the previous installation. Checks found 1018 conditional
draws, 2615 regular draws, 1080 reflection vertices and seven panes.
The previous archive failed the new tile check as expected. Match setup
still needs to supply the layout, routes, starts and pickups. Edited light
colors and pulses remain outstanding. No gameplay, visuals or FPS verified.

### Build 82 - Custom Arcade matches

White on Arcade's level selector opens the MapMaker browser. This is an
Xbox binding chosen for this port. A selects a built-in or saved layout
and returns to mode selection. Y cancels. Left or Right on the level
selector resumes standard arenas. Options and character confirmation
still precede the match. The editor and the browser have separate state.

Match setup passes the selected layout as level 100. lvCreateTileSetSetup
supplies the start roles, mode masks, pickup categories, heights and
restore amounts. lvGetPropNum selects the theme's bag and armour models,
including the two Virtual icons. The installer generates mapplay.xmp and
checks the equipment catalog against Arcade. The native loader builds
waypoints and items, applies normal level validation, then passes the
layout and seals to world loading. The mapplay log records setup totals.
Keep the build 81 geometry conversion and regenerate the levels directory.

Offline checks on ten templates resolved 130 starts and 232 pickups.
One start on template 4 (tile type 11, local pad 1025) has a floor four
units below its authored height. The other 361 placements have a floor
within 1.25 units in their source tile. Existing ground placement remains
in effect. The mapspawn log reports missing ground or large adjustments.
Check that start and disconnected layouts in play. The Xbox cross-build
and installer checks passed. Map selection, team behavior, placement,
audio, lighting, memory use and frame rate await runtime verification.
Edited room lighting and pulses are still outstanding.

### Build 83 - MapMaker lighting

The editor now edits the effect and phase alongside RGB. The byte formerly
named rate is the reversed phase in twelfths of a cycle. Its on-disk layout
is unchanged. The native loader applies the mmSaveMapFile and partColour
channel scaling to placed vertices. bgTileLoadLevel and roomlightTick
supply the dim level, flicker probabilities, flash and sine periods and
phase. Room state advances once per unpaused game tick for all views.
The maprooms log includes animated and dim room counts. The room shader
uses the interpolated intensity with a floor of 15 capped by source color.
The cached ambient term for actors and lit pickups follows room intensity.
This approximates the original per-vertex rounding for interpolated light.

The ordinary room program remains 12 instructions. Maps with variable or
dim light select a 24-instruction variant at load. The longest combination
uses 134 of 136 instruction slots. Offline checks counted 239 steady and
31 pulsing tiles in ten templates and compared 61440 channel/intensity
pairs in a mathematical model. The Xbox build and installer checks passed.
No shader execution, appearance, menu layout, pulse timing, random sequence,
glass, decal brightness or frame cost has been verified in play.

## Trigger and discharge timing in build 84

gunPlayerFire debits ammunition before testing the definition's delay.
gunUpdateParts releases a pending shot when hand age reaches that delay.
Previously all local weapons discharged on the trigger tick. Choices 12
and 13 now wait five ticks, 27 through 29 wait four, in both fire modes.
Spin and lever motion start with the trigger. Each hand retains its mode
and weapon through release while the other can still fire. Recoil, rumble,
flash, shot sound, casing handling and projectile emission follow release.
Cartridge ejection now sees the firing pose including pitch.

Compared definition delays and reload guards for all 24 primary weapon
types used in the selection table. The ten delayed mode combinations fit
their press and repeat intervals including paired half intervals. The
manual XBE compiled and passed offline installer checks. [TS:windup]
counts accepted triggers, releases by side and late releases. Check tap,
hold, alternating hands, last round, weapon change during windup and
pause in play. Shot alignment, actual sound, recoil strength, flash duration
and performance remain unverified. Bot firing remains separate.

## Per-shot muzzle pose and launcher rounds in build 85

The transparency heuristic missed gun23 part 1. This opaque muzzle disc
was submitted with the weapon body even between shots. XLVL and XMP2
now include flash parts, rotation pivots, firing delays, mechanism stages
and reload guards. Regenerate all levels and mapplay.xmp together.
playerFireShots uses a random roll around the muzzle, with six sectors
and five degrees of jitter for definitions 1 and 19. Gun5 has no rotation
marker. Its fixed part 2 is inferred from the geometry. Carried models
retain their own child visibility in the other players' views.

The launcher drum used to draw all eight rounds. resetPlayerGunReload and
playerFireShots give chamber order 2,9,8,7,6,5,4,3. Restore loaded rounds
at the reload midpoint and hide each spent round independently of spin.
[TS:muzzle] counts opaque and rotated flashes and hidden chambers.

Offline checks covered all 32 armed choices, 24 alpha flashes, one opaque
flash, chamber masks for loads zero through eight and the previous level
bytes outside the changed fields. Manual Xbox build and installer checks
passed. Confirm muzzle visibility and rotation, drum timing, split-screen
views, effect blending and frame cost in play. The separate spark particle
effect is still missing. This does not establish the cause of every flash
seen in the earlier four-player capture.

## Gun sparks in build 86

playerFireShots attaches particleNewGunSparks to marker zero on choice
27, also the second lever pivot. The effect is restricted to the shooter.
Both trigger modes have 60 tick intervals, so one 18 tick group per player
covers the lifetime. The original ellipse2 texture is already in the pack.
The installer checks its dimensions. The NV2A program projects both ends
of each arc with a 60 ms separation, gravity, width proportional to screen
length and fading additive color. Cosmetic randomness is independent of
the simulation. [TS:gunSparks] reports groups, draws, quads and view mask.

Manual cross-build and installer checks passed. The program uses 72 slots
within the restorable model range. Offline arithmetic checks covered 18
ages and 10/5/2/2 quads per layout. Verify the lock position during recoil,
movement inheritance, depth, brightness, clipping, split-screen isolation,
shader switching and frame times in play. Exact particle samples and
subpixel rounding may differ.

## Controller lifetime and gameplay handoff in build 87

The front end and each match previously opened separate controller sets.
One title-owned set now survives sign-on, loading, gameplay, retries, demo
playback and results. The physical reset chord is checked before suppressing
any input, including when a controller is first detected. Loading polls
before match allocation and after sample loading. This does not sample
during a single blocking read.

New attachments establish a baseline without generating button presses.
A device replaced in one poll reports a missing seat for that poll. The
[TS:ports] masks record attachment, detachment and same-poll replacement.
Buttons held at the end of loading or when resuming are ignored in play
until individually released. This includes a held trigger on another seat.
The player can still press other buttons immediately.

Manual cross-build, compile-time button handoff checks and installer
checks passed. No controller was exercised. Verify non-contiguous port
ownership, replacement during confirmation, custom A-to-fire, pause,
retry, title demo cancellation and dashboard reset in the integrated pass.
SDL player index fallback still assigns the first free slot when the
driver does not provide a usable index.

## Signed-in progression in build 88

signon_pageTick calls statsCombine after sign-on. The solo case selects
one player's stats. Multiplayer keeps the best nonzero time for each
mission, difficulty and player count across the signed-in profiles.
Challenge wins from those profiles contribute to availability. Earlier
builds consulted the console-wide campaign even for unrelated sign-ons.

Rebuild eligibility at sign-on and after results. Save both participants'
co-op times, solo times, challenge records and statistics together in the
player bank. Keep console options and the older shared campaign intact.
Recheck maps, challenges, bots, weapons, characters, credits and cheats
for the active seats. An unavailable saved bot preset uses the first set.
Unavailable custom bot entries are hidden without erasing the stored IDs.

TSNB extends TSNA with co-op times and a migration mask. The prior bank
did not identify co-op participants. Returning pairs of older profiles can
still use legacy shared co-op times. New profiles do not inherit them,
and deleting a profile clears its eligibility. This compatibility choice
can expose an old time to a different returning pair. Shared solo and
challenge data with no attributable owner stays in the older campaign
file and does not unlock rewards on a new sign-on.

The manual XBE compiled and installer checks passed. Synthetic bank checks
covered long names, offsets, legacy and mixed pairs, deletion and checksum
changes. [TS:progress] logs active profiles and challenge flags. Actual
save migration, power loss recovery, credit texture residency, sign-on
changes and reward transitions still need verification in play.

## Per-player progress confirmation in build 89

setStatsUpdatePage and statsupdate_pageTick walk eligible sign-ons after
the reward notices. The original text at index 481 asks whether to update
saved game data. The Xbox front end now asks each seat on return from a
finished game. A accepts and Y declines. The previous automatic write on
opening results is removed. Restarts accumulate results until the front
end returns. Leaving through IGR before confirming can lose those results.

Snapshots preserve the previous history, solo and co-op times and Challenge
scores for every pending sign-on. A write temporarily restores all other
unconfirmed records. Changes to controls cannot commit them. Declined
results stay live until sign-out and can be included in a later explicit
update during the same sign-in. Retry repeats only the write. The prior
generation remains available while the next slot is written and flushed.
The Xbox adaptation uses the hard disk. Back plus a fresh Y on a connected
controller skips only an absent seat. No other controller can approve it.

The manual build and installer checks passed. An offline decision model
covered 120 save, decline and retry sequences across one to four seats.
[TS:update] records the responding seat, choice, result and generation.
This does not prove the actual save path, prompt timing, error handling,
disconnects, dashboard interruptions or subsequent reload on the console.

## Build 90 level entry

The original guiLoadingGfx draws over the last page during a deferred level
change. The manual build now keeps the character panels and previews through
the confirmed launch frame and draws the same treatment on the idle title
before a recording. Both paths drain that frame before releasing menu art.
Boot artwork remains separate. The log records submission only.

The supplied label 364 and font 4 give LOADING a 117 by 13 extent at
(261,105) on the 640 by 224 canvas. Offline checks covered the installed
glyphs and manual XBE. Check actual presentation, sound continuity, demo
entry and the transition back from gameplay during integrated verification.

## Build 91 controls and preferences

This supersedes the combined editor in build 36. Pause Setup and the White
shortcut at sign-on now offer Setup Controls and Preferences separately.
The supplied page tables at 0x32a718 and 0x32a8e0 specify five and four
rows. The vibration mode is unavailable when vibration is disabled. Left
and Right select a configuration. A on Custom opens the eighteen mappings
and Accept Changes from 0x32a318. Y there restores just the bindings
snapshot. Leaving the parent page saves changes and applies them to that
seat. Xbox button names and the compact six-line layout are adaptations.

playerprefsNew writes 0xfd. setup_vars takes bit zero for Inverse Look
and the original Yes/No table maps one to Yes. New profiles now enable it.
Existing profiles keep their saved setting. The default also applies to
the unsigned title recording player. Check vertical direction and demo
tracking during the integrated pass.

Xbox compiler assertions exercised binding cancel, acceptance, parent
settings and the vibration mode selector. Offline checks compared the
thirty menu entries against original IDs and native source, checked the
custom mapping order and validated the manual build and catalog. Physical
controls, visible labels, save reload and split-screen behavior await play.

## Build 92 recoil timing

gunUpdate reads barrel pitch at 0x2925d0. In the firing state it calls
gunUpdateParts at 0x292f1c before gunPlayerFire at 0x2931f4. A delayed
discharge inside gunUpdateParts at 0x2912f4 precedes translation, rumble
and decay. The prior renderer read live recoil after all of these steps,
advancing ordinary shots early and reducing delayed kicks before display.

Each local hand now samples its pitch and translation separately. A normal
shot feeds the following tick. A delayed release updates translation and
motor strength on release, with the recovered pitch read next tick. Gun,
case and spark transforms use the samples available at each event.
Catch-up still draws the final pose and retains the largest motor pulse.
Weapon exchange, respawn and bag suppression clear the affected samples.
[TS:recoil] records peak kick in thousandths of a world unit and upward
pitch in thousandths of a degree at foreground pose construction.

Xbox compiler assertions checked sampling and recovery. Compared nine
coefficients per mode across 32 installed choices and both triggers in one
converted level against the supplied data. Ten of the 64 modes have windup.
The manual build and installer checks passed. Confirm actual barrel motion,
flash alignment, delayed shots, paired fire, sound and controller response
at both resolutions. Pose counters alone cannot verify visible recoil.

## Build 93 shot origins and near walls

playerFireShots selects the first-person marker at weapon offset 0x154.
A negative index selects the local origin. The flash pivot at 0x16c differs
on five choices. XLVM and XMP3 add this vector to each view record. Rebuild
all levels and mapplay.xmp together with the installer for this XBE.

Local hands transform the marker through the sampled gun and camera pose.
Auto aim stores the target until discharge and resolves the direction from
each barrel. Manual aim retains the original sight direction and spread,
so a nearby impact can be offset from the crosshair. NPC origins are unchanged.
The initial eye-to-muzzle check uses mask 48 for straight shots and 112
for other projectiles. One test covers all pellets per hand. A blocked
launch feeds that surface into the first impact, bounce or attachment.
[TS:origin] records right, left and obstructed discharges.

Manual Xbox build and installer checks passed. All 992 origins across
30 level files and MapMaker matched the supplied markers. Removing the
added vectors and restoring format tags reproduced the prior catalogs
byte for byte. The installer compares the expanded equipment region.
Check close walls, glass, angled cover, crouching, paired fire, rocket
bursts and mine attachment in play. Camera and hand pose agreement,
actual impact positions and the cost of the extra query remain unverified.

## Build 94 local TNT

The previous player weapon path threw both kinds of TNT immediately.
gunPlayerFire starts primary fire in state 15. gunUpdate states 15 to 19
now drive the two hand motions, ignition cues 186 and 178, motor pulses,
hold, release, expiry, stow and redraw. Ammo is spent at trigger acceptance.
Alternate fire still throws immediately. gunFire subtracts 0.4 seconds
from hand age for both projectile clocks. An expired charge has zero
launch speed and skips the throw sound. NPC timing is unchanged.

XLVN and XMP4 store the two updateFuse markers in TNT's unused root
pivots. Regenerate levels and MapMaker data with the installer. The fuse
emits two groups per three ticks into the shooter's view. Thirteen group
slots per local player cover twelve concurrent fuse groups plus a gun
spark. The owner shares one material and projection for these groups.

The Xbox compiler checked 129 release schedules, both cues, expiry and
the 24 plus 21 ticks of stow and redraw with a spare charge. Offline
checks covered both markers in all 31 catalogs and sample presence for
139, 178 and 186. Other catalog bytes apart from tags matched build 93.
[TS:fuse] counts priming, release, expiry and alternate throws.
Verify hand motion, sounds, motor pulse, close cover, self damage,
last charge, bag pickup and all four players lighting fuses together.
Build 94 cancelled the animation on bag pickup. See build 95.

## Build 95 hand transitions

gunUpdate (0x292358, 0x292f28) sets the requested weapon to absent
for a restricted hand. gunLeftHandAble checks the bag and
gunRightHandAble also checks rule 0x800. The native local hands now
finish pending fire, reload or fuse motion before lowering. The HUD
and carried meshes follow the actual hand. New fire stays blocked
during the restriction. The desired loadout survives delivery.

playerFireShots (0x28ef84) and gunUpdate (0x293bf0) put mines and
bricks down for 24 ticks before raising the next one. The last remote
mine keeps the detonator available while linked. Without ammo the
hand exchanges directly, including the last TNT stick (0x294030).
The Xbox compiler checked stow depth and duration. Offline checks
compared weapon IDs and duration with the supplied executable.
[TS:draw] counts bag lowering, stows and redraws.

Still unverified in play are the transition poses, ammo display,
sound timing, remote detonation and bag pickup during each action.
Bot carrying still uses its separate suppression path. Exact HUD
cutover and selection input during restrictions need comparison.

## Build 96 cycling and split ammo displays

gunTick (0x294720) checks next then previous independently. A bag
can block drawing and firing while leaving both selection inputs
available. The new selection is used when the bag leaves the hand.
Manual cycling and empty weapon replacement now share the eligibility
checks from 0x294c30, including linked remote mines and identical
right guns while the left is occupied. getnextcombo and getprevcombo
skip bare hands in Behead the Undead while reserve shells remain.
The compiler checks wraparound in both directions for both lists.

hudGfx (0x2b33d4) checks gunIsLeftGunVisible on the left only. Hide
that ammo readout on bag pickup or a mismatch between the requested
and drawn right gun. Keep right ammo until the right hand is empty.
The mesh still follows the hand motion. All 31 offline catalogs
matched the original order, and all paired choices use equal gun IDs.

[TS:selection] counts cycle presses, changes with a bag and changes
with both guns restricted. Verify actual button edges, HUD cutover,
delivery, linked mines, and switching during reload on all four pads.
Input counts are diagnostic only. Original StatsAdd 60 persistence
has not been established. Bot carrying still needs separate review.

## Build 97 game type and Arcade navigation

The previous front end inserted MapMaker between Challenge and Credits
and put map loading behind White on every arena. The table at 0x354ff0
and gametype_pageTick instead define six actions. Their coordinates,
conditional rows and the vertical shift when Challenge is locked now
drive a dedicated page. Player-count restrictions dim Story and
Challenge. The original Back hint uses the Xbox Y label here.

arcade_pageTick cycles the 18 arenas and level 100 (0x354aa0).
The last entry offers Load Map... and Edit/Create New Map... below any
modes available for the loaded map. Both paths return to Arcade.
Browsing away retains the loaded layout during setup. Selecting a map
does not start gameplay. An edited file must be loaded again to replace
the current selection. The Arcade log records entry into each route.

The Xbox compiler checked both navigation directions with all four
Challenge and Credits combinations. Offline comparisons covered the
six rows, labels, MapMaker slot, action names and glyph heights.
Still check visual alignment, disabled appearance, menu sounds,
transitions, profile changes, loading after editing and cancellation
with real input. The original front-end effects and page transitions
are not fully reproduced. This supersedes the earlier MapMaker routes.

## Build 98 page navigation and Story

The title records at 0x356460 link only left and right. Endpoints
are silent. The initial item in Select Game Type is Arcade. Story
starts on Easy and retains the confirmed difficulty when returning.
The three links at 0x354d48 cycle among difficulties. The mission
name is outside that cycle. Left and right still browse missions.
The native Story page uses separate difficulty and record columns,
the original -- for no time and dimming on unavailable choices.
A on an available difficulty enters character selection. A separate
confirmation is still required to start play. Start remains restricted
outside the title to prevent an unintended launch.

frontTick copies the destination page's saved cursor. The original
frontfxPageIn and frontfxPageOut return immediately. pageIn plays
143 and pageOut plays 142. Major setup entries now play the page
cue instead of a generic button click. Only the match launch needs
to preserve that sound during sample pool replacement. [TS:pages]
counts entry cue requests separately from back or denial requests.

Compiler checks cover difficulty wrapping. Offline checks compared
both initial cursors, title and Story links, difficulty names and
five nonempty menu samples. Still verify cursor return after sign-on,
blocked choices, transitions, record alignment and audible timing.
Sign-on zoom, split panels and exact per-page effects need further
comparison. No runtime or current performance claim follows.

## Build 99 sign-on list and shared dialogs

signonplr_pageTick 0x23ebf4 checks the seat and every player's state
before returning to the title. Only player one can leave the list and
only while every seat is browsing or ready. A ready player can withdraw
independently. The old code let anyone dismiss another player's editor.
makesignonmenu and the headers at 0x355150 and 0x3563c0 supply ordering,
unavailable names and the New Player and Load Sign Ons entries. The
native list scrolls up to five rows solo and eight in split screen.
Reserved names dim. Row spacing and panel placement still need review.

Load Sign Ons checks the two Xbox hard disk banks again and imports a
newer valid generation. The same storage is read automatically on boot.
The Xbox adaptation keeps 16 slots and omits memory card selection.
Reload requires all seats browsing and no unsaved edits. Delete and
reload use soZoomStart and soZoomGfx geometry and the original mm_edge
border. The initiating controller must confirm deletion after the
question is submitted. A failed write restores the in-memory profile
and its history. A reported flush failure can leave the new disk slot
uncertain until restart. Timesplitters.log records the dialog outcomes.

Compiler checks covered sparse, empty and full lists, scrolling bounds
and wraparound. Offline checks covered the two action IDs, texture,
panel bounds and ten zoom steps for each player count. Actual simultaneous
input, keyboard overlap, save failures, reload, audio and presentation
remain unverified. No console or emulator session ran.

## Build 100 multiplayer pause readiness

The pause initiator could resume while another player was changing a
profile. In the original, ingamemenuPause (0x2129e0) marks the other
seats waiting. main_pageTick (0x2122c0) and ingamemenuExit (0x212b50)
toggle participation and ingamemenuCheckUnpause waits for all menus
to close. The native session now resolves all seat changes together.
Start or Back opens a waiting player's menu. Closing the last menu
resumes gameplay. The reconnect overlay preserves participation.
Timesplitters.log records the initiator, controller port and open seats.

The manual Xbox build passed compile-time checks for idle, joining,
cancel, nested input, last exit and simultaneous exit and join.
Offline checks matched text IDs 422 and 1121, cue 222 and the compiled
prompts. The original finished-player exemption, mode-specific tabs,
live reconnects, simultaneous edits, presentation and audio still need
verification. No console or emulator session ran.

## Build 101 post-match controls

This supersedes build 44's player-one A shortcut for ordinary results.
The original ingamemenuRoot table at 0x39a4a0 enables Start for modes
1, 2, 3 and 5 and tests the completion flag in Story. Challenge clears
that permission. main_pageTick at 0x212458 handles Start per player.
ingamemenuCheckUnpause at 0x212c24 checks each seat before gameLevelQuit.

In those matches and completed Story, Start now marks each seat ready
or returns it to the results. Only the last ready action leaves results.
Disconnect clears readiness and the reconnect panel names the assigned
physical port. Failed Story, Challenge, Last Stand and Escort use player
one's outcome page for retry and quit. Those controls no longer restart
play from statistics or awards. B and Back remain Xbox aliases for Y.
Timesplitters.log records changed readiness and missing seats.

Compile-time checks cover one through four seats, held inputs, reentry,
disconnect, retry ownership and tab restrictions. Offline checks covered
the original dispatch table, button masks and manual XBE diagnostics.
Source inspection traced staged records through retries to the existing
per-seat save prompts, which require release of the decision buttons.
Live co-op completion, transitions, audio, save persistence and timing
remain unverified. No emulator or console session ran.

## Build 102 Story co-op death and pause

playerOnGroundDie (0x280638 through 0x280664) opens the Story player's
menu on death. ingamemenuRoot marks that seat finished at 0x2126bc.
ingamemenuCheckUnpause skips it during play at 0x212bfc. The native
death camera previously stayed on screen alone until the round ended.

The HUD now supports a panel in just the eliminated player's viewport.
It shows Game Over and Awaiting other players (text 451 and 422), with
Left and Right for statistics and Up and Down for pages. The other
player keeps playing and can independently pause and resume. Reconnect
prompts temporarily replace the panel. Final results take over once the
round ends. Timesplitters.log records the waiting seat mask and tick.

The manual build checks both loss orders, solo death, total loss and
Last Stand exclusion at compile time. Offline checks matched the original
dispatch, labels and pause exemption. Live camera and panel timing, tab
presentation, simultaneous disconnects, sound, progression and performance
remain unverified. lvTickPlayer's separate Select menu during active play
(0x226690) is still missing. No emulator or console session ran.

## Build 103 personal in-game menus

lvTickPlayer routes Start to ingamemenuPause (0x226668) and Select to
ingamemenuStart (0x22669c). frontTick clears gameplay input after reading
the page at 0x22cc74. Back now opens an individual Xbox menu without
stopping the simulation. The session keeps navigation separate from
weapon, movement and respawn input. Closing the page consumes held buttons
only on that controller. The physical reset chord precedes both paths.

A Start press from another player preserves existing pages during global
pause. Reconnect restores the individual panels and Story death replaces
the lost player's menu. Live control edits take effect immediately. To
avoid write-through saves during play, persistence waits for global pause
or round exit. A power loss before then can lose those edits. Failed
flushes are logged. Existing result snapshots stay excluded from the save.

Compile-time checks covered all 16 seat masks, simultaneous Start and
Back, nested input, neutral sticks and buttons, and attachment state.
Offline checks covered the original dispatch, input clearing, manual
XBE hints and diagnostics. The initial tab in solo play, live controller
routing, reconnects, saves, reset, audio and frame times need verification.
Neither emulator nor console was launched.

## Build 104 muzzle lifetime

gunUpdate clears first-person and carried visibility at 0x2923b8 and
0x2923d4. playerFireShots and chrMuzzleFlash set the visibility bits on
release. The native renderer used a mask accumulated over the presented
frame. A shot early in catch-up could therefore appear with a later
hand pose. A paused frame retained the last mask indefinitely.

Native releases now stamp both hands with the simulation tick. First-person
and carried draws consume only the final tick and suppress muzzle geometry
when paused. A release on a skipped simulation tick can go unseen. The
muzzle log counts local release pulses before the last catch-up tick and
same-hand flashes on consecutive draws. Those counters do not detect stale
pixels or guarantee a visible shot. Recoil and rumble timing are unchanged.

Compile-time checks covered paired fire, a hand change, paused and skipped
ticks, and throwables. Offline checks compared all 32 choices across 31
catalogs with the installed mesh archive. Each contained 24 translucent
first-person muzzle choices, one opaque and 24 carried models with flash
children. The manual build passed. The cause of the earlier capture is
still unconfirmed. Inspect actual shot sequences, pause, switching and
split-screen output at both resolutions. No console or emulator ran.

## Build 105 trigger cadence and magazine transfers

gunUpdate advances trigger cooldown at 0x29239c. gunUpdateParts advances
a separate mechanism timer at 0x2912bc, except when parked at -1.
gunPlayerFire at 0x28f0d8 takes the dry path for repeat attempts on an
insufficient magazine. Only a new press with enough reserve can enter
gunReload there. The native path previously refilled both hands on held
attempts and reused trigger age for pump motion and the reload guard.

The native hand now has its own mechanism timer for delayed shots, pump,
cylinder and reload guard. A held dry attempt leaves the magazine alone.
A fresh press can reload the selected hand. Manual reload and trigger
release still check hands in order. Equip and reload share a transfer
that preserves partial magazines and debits only the rounds moved.
The reload log distinguishes manual, idle, fresh press and held dry events.

The manual Xbox build passed compile-time checks for partial paired loads,
guard boundaries, repeats and multi-round costs. Offline checks compared
both trigger intervals, ammunition costs and guards for 64 modes in each
of 31 catalogs. Visual timing, reload sounds, switching under fire, limited
reserve, dual wield and auto-switch behavior still need live comparison.
No emulator or console session ran.

## Build 106 ammunition pickups and first weapon notices

pickupPropTick passes the reserve count from before gunAddAmmo to
gunPickedUpAmmo (0x26af08 and 0x26af3c). The native ammo pickup only
credited inventory. A local player with no prior reserve and no rounds
in that group's right magazine now reconsiders owned weapons in that
group. Always and Best compare ranks, Never skips the scan, and the
later combination ID wins an equal rank. The original checks the right
magazine last for all eight matching pairs. Bag restrictions still
control which hands are drawn.

The first acquisition of a weapon combination now sends the original
Got the message to the collecting player's fixed HUD channel, even
when the weapon stays holstered. The message log counts first notices
and ammo-driven selection changes. The pickup sound table already
matches the game's selection-based dispatch at 0x3a7f20.

Compile-time checks exercised preference modes, loaded and empty
magazines, previous reserve, rank ties and bots. Offline checks matched
all 32 weapon names to the supplied image and verified the paired IDs
and manual XBE. Live switching, HUD placement, sound and split-screen
ownership remain unverified. No emulator or console session ran.

## Build 107 Arcade Options

The scrolling list hid rules and required opening separate editors for
preset changes. The original tables at 0x354078 and 0x354118 define
the three fixed actions and 37 fields across six modes. The initial
selection at 0x3545b8 is GO! The native page now shows all fields,
skips disabled team settings and omits both sets in Last Stand.
Left and Right cycle available presets. A opens the selected editor.
GO! or Start checks the roster before character selection. The options
log records the selections, destination and save status.

The manual XBE compiled. Offline checks matched the field and action
IDs, initial cursor, preset labels and font widths against supplied
data. Positions are approximate. Detailed editors still use generic
lists. Controller navigation, saves, audio, transitions and rendered
appearance await the integrated first pass.

## Build 108 weapon and bot setup

This supersedes the generic editors in builds 41 and 42. The original
weapons_pageTick (0x2333f0) and chrsets_pageTick (0x2345f8) edit sets
in place. Back in the native drafts discarded changes unless the player
found an added Accept Changes row. Back now cancels a pending placement,
leaves editing, or saves changes and returns from the set selector,
depending on focus. Always start with gun stays on Arcade Options.

The two catalogues show ten available entries beside the five weapons
or ten bots. A enters editing. White removes the last weapon or clears
a custom bot and shifts the remaining rows up. X copies a bot field.
A selects a source and confirms a destination. An existing bot swaps
slots on confirmation. Adding from the catalogue inherits the previous
occupied row's settings and enables the new bot. Preset identities stay
fixed. Non-team modes skip team editing. The [TS:set] exit line reports
the preset, weapon or active bot count, changes and error status.

The manual XBE compiled with assertions for list wrapping, cancel,
swap, placement and removal. Offline checks matched the 64-character
order, initial focus, headings and six menu cues. The longest bot name
measures 199 units and is scaled to fit the selected column. Panel
shading, arrows, skill bars and Xbox button hints are adaptations.
Visuals, cue playback, controller navigation, actual rosters and save
persistence after reboot still need integrated verification.

## Build 109 character selection and sign-on teams

The state table at 0x3a1cd0 and chrplayer_pageTick select character,
optional handicap, optional team and ready in that order. The native
page had the last two choices reversed. A or Start now confirms in
Arcade, Story and Challenge. A single legal team skips the team page.
The flash, motion and acting cue begin on character confirmation.
Back reverses each player's own choices. Only player one can leave
from the character stage. Launch requires a fresh host confirmation
after everyone is ready. An additional same-team veto in the port
was absent from the original ready loop at 0x237d4c and was removed.
Arcade Options still checks roster size and Escort roles.

Arcade now uses the numeric character fallback at 0x237fa8 and the
initial character and team from playerprefsNew. Team choices follow
the sign-on across seats. Fixed teams do not overwrite preferences.
TSNC adds sixteen team bytes before the checksum. The reader verifies
TSNB before migration and retains its existing co-op eligibility bits.
Older banks default to red. Deletion resets the team and restores it
if storage fails. Preferences are persisted on match confirmation.

The manual XBE compiled. Static assertions cover forward and reverse
navigation, restricted teams, non-host Back and the launch gate.
Offline checks matched eight input masks and modeled a TSNB migration.
The [TS:select] records trace each stage and final ready mask. Actual
save migration, animation and voice timing, controller behavior and
match transitions remain unverified. No console or emulator ran.

## Build 110 Story weapons and ammunition

The original lvGetGunComboNums (0x227790) supplies the set to enemy
spawns, lvGetPropNum and lvLevelSetup. The port applied the rocket and
brick replacements to enemies only. Rules::weaponChoice now resolves
the same choices for fixed enemies, reinforcements, weapon placements
and ammo boxes before mesh and sound selection. Empty placements stay
empty. Challenge, Last Stand and Arcade retain their own equipment.
The [TS:story-items] load record includes the five resolved choices
and actual spawned gun and ammo group masks.

The manual Xbox build compiled. Static checks cover all 32 IDs, zero,
both overrides, precedence and mode isolation. Offline comparison with
the supplied image checked 47 weapon and 12 ammunition placements,
358 enemy posts and 352 wave records across the nine missions, plus
the converted model, ammo group and quantity for each pickup variant.
Controller profiles route through assigned ports and Session captures
held menu buttons after loading. Runtime handoff, inventory, sounds,
models and memory use with these selections remain unverified.

## Build 111 manual aim and automatic lookahead

playerTick at 0x282050 tracks idle, manual and returning states. The
old boolean immediately pulled pitch toward level when a moving player
released the look stick. A manual adjustment now inhibits lookahead
until longitudinal movement returns to neutral. An automatic return
already underway continues through a stop, decaying five percent per
tick until within half a degree. The profile switch gates that correction.
Hold aim now starts on a fresh press as at 0x28162c. If a menu consumed
the release, the absence of a held button also clears hold aim. Toggle
aim survives release. Hold crouch still follows the button level.

The manual XBE compiled. Static checks covered both directions, run
threshold, interruption, neutral, disabled correction and hold/toggle
edges. Offline checks matched rates, masks and thresholds to the game
image. [TS:look] counts sight entries and ticks in each player's sight,
manual and returning states per segment. Physical stick response,
respawns, changes during pause and rendered sight alignment remain
unverified. No runtime or performance measurement was taken.

## Build 112 remote mine controls and bot deaths

The original gunUpdate checks held secondary fire (0x29318c).
gunPlayerFire branches to detonation at 0x28f088 before spending
ammunition or restarting the throw timer. A held trigger now works
when the hand becomes ready after throwing. Detonation clears the
owner's links, plays cue 195 once for a nonempty selection and switches
away when out of reserve. The enemyDie call at 0x2c6fc4 also releases
the dead bot's linked mines. Retired flights lose their links during
compaction to prevent a second selection. Mines already advanced in
the death tick publish their burst on the next update.

The manual Xbox build compiled. Compile-time checks cover ownership,
link state, repeated selection, settled and flying mines and input
thresholds. Offline checks matched both action timings and ammo group
across 31 catalogs, original dispatch targets and the installed cue.
[TS:attachments] adds heldDetonations, deathMines and emptyDetonators.
Throw transitions, blast timing, sound and switching remain unverified
in play. No performance measurement was taken.

## Build 113 character confirmation playback

The earlier per-visit voice suppression missed the per-seat character
reset at 0x242288. Returning to browsing now cancels a pending cue or
stops the voice. Confirming again starts a fresh performance. The call
at 0x2428d0 requests a delay of one tick. Each seat now requests its
cue on the first menu update after the animation starts. [TS:acting]
records character, seat, cue and elapsed display ticks.

Clips 524 and 525 hold their starting pose while browsing, following
animTick at 0x242008. Character 29 retains the 0.55 rate for idle and
action only. The subsequent clip starts at normal speed (0x243144).

The manual XBE compiled. Static checks cover cancellation, repeated
updates, reconfirmation, tick rollover and pose rates. All 64 installed
preview records matched the original animation and voice tables, with
the existing idle substitution for missing end clips. Accessory props,
missing end clip behavior, audible sync, stage transitions and simultaneous
confirmations still require review. No runtime measurements were taken.

## Build 114 selection playback and final poses

Reconvert levels for XPV3. The manual XBE now expects the new
levels/preview.xpv. The installer preserves the absence of an exit
clip for 16 characters instead of assigning their idle clip. animTick
at 0x24313c skips setAnim in that case. These actions hold their
final pose. The preview log counts loaded characters without an exit.

The installed directory carries one loop bit per phase. animReset
and animMake override the file properties, including non-looping
idle 476 and exit 692. calPropMatrices at 0x214440 tests bit zero and
wraps only after passing the final key. Preview playback now applies
that rule to browsing, confirmation and exit clips.

The manual XBE compiled. Offline checks compared all 64 rows and
192 phase entries with the original table and animation overrides,
including all 16 missing exits. The installer check passed with the
regenerated directory. Actual pose transitions, accessories, lighting
and sound remain unverified. No runtime measurements were taken.

## Build 115 pause entry before gameplay input

lvTickPlayer routes a fresh Start press to ingamemenuPause at 0x226668.
The port previously waited until after rendering to handle the press,
allowing a whole batch of up to five simulation ticks with the same
input. Session now resolves the first eligible seat before scheduling
ticks. Disconnects take precedence. A personal page or a Story waiting
page keeps its own Start edge. Title recordings retain their own exit
path. The menu consumes simultaneous edges once and prepares all panels
before submitting the first paused frame.

[TS:pause-entry] reports the seat, level tick, elapsed simulation ticks,
queued work and browsing mask. Expect zero advanced and queued on entry.
The manual build compiled with 1,024 combinations of player count, occupied
seats and Start edges checked at compile time. Offline checks covered
original dispatch, source ordering and the XBE diagnostic. Confirm in
play that firing and movement stop on Start, existing panels survive,
disconnect recovery works and held buttons stay suppressed on resume.
No runtime measurements were taken.

## Build 116 hand roll and vibration

gunUpdate at 0x2923ec samples the level clock and previous tick at one
degree per tick. Each equipped hand draws a new amplitude on the rising
half crossing (0x2924cc). Roll starts at minus two degrees with opposite
swing directions for paired hands. playerFireShots reads that rotation at
0x28e888. The native gun previously applied only reload roll.

Compute the wave and three vibration axes once per simulation tick with
the existing 2048-entry sine table. Use the same sampled pose for shot
origins, sparks, cases, shell release and the visible mesh. Random draws
occur in simulation only. This changes the random sequence during play.
[TS:recoil] adds per-hand swing counts. Existing shot impulse and recovery
timing are unchanged.

The manual Xbox build compiled. Offline checks covered original constants,
ten cycles, paired directions and five transform consumers. Compile-time
checks cover the threshold and the shared roll offset. Confirm actual
gun motion, barrel alignment, paired shots, demo routes and frame cost in
play. No runtime measurements were taken.

## Build 117 independent save recovery

The startup path used the result of validating story0/1.dat to decide
whether to read players0/1.dat. When both settings slots were invalid,
valid profiles, controls, times and Challenge results disappeared from
the menu. Sign-on now checks the mounted E drive independently. Invalid
settings remain protected. [TS:storage] reports each family's startup
status separately. Both writers require a complete write, flush and
close before advancing the saved generation. File layouts are unchanged.

Creating a name previously ignored a failed write. The Xbox recovery
panel now keeps the draft and restores the previous bank until the player
chooses A to retry, Y to edit or Start to continue unsaved. Retry and
continue recheck duplicates and capacity. Continuing puts the profile in
the live bank, so a later successful save can include it. This panel is
an Xbox-specific decision for hard disk errors.

The manual build compiled. Static checks covered decision buttons,
source ordering and compiled prompt text. The offline profile decision
model and installer checks passed. Read failures, disk-full handling,
power interruption, recovery and actual progress after reload remain
unverified on the console. No runtime measurements were taken.

## Build 118 Challenge deadlines and failure reports

gameLevelTick calls challengeTick before the separate Arcade timer
(flag 0x4000, absent from all 27 Challenge setups). Challenge time
conditions now decide outcomes directly. challengeMessagesTick at
0x21f864 uses only a time failure condition and a strict remaining
interval below 600 ticks. Nine challenges qualify for a single Hurry up!
message and cue 200. [TS:challenge] logs hurryTick or zero.

The failed results panel now follows challengeGetDisplayFailed. Reuse
the live heads, glass, barrels or bags counter where requested, report a
fallen escort by name, and distinguish the King's death, competing with
him and his team's kill total. Heist reads the team's current bag count
even when its failure condition stops evaluation before the score row.

The manual Xbox build compiled. Static checks covered the warning
boundary. Offline checks compared condition and display dispatch across
27 installed entries and verified compiled labels. Actual HUD layout,
audibility, completion timing, retry and saved records remain unverified.
No runtime measurements were taken.

## Build 119 Arcade countdown, scoring and Knockout bags

gameLevelTick at 0x21e584 checks remaining time before subtracting elapsed
ticks. Use strict thresholds and issue at most one warning per update.
gmDeathmatchTick at 0x21d4ec requires a positive net score for First kill.
The round log includes the first scoring slot (-1 until awarded).
gmCtfTick and gmKnockOutTick compare each team to the exact bag limit.
Deathmatch keeps its at-least comparison. Ties retain entry order.

Knockout now assigns an inactive bag to a free spawn pad independently.
A dropped bag no longer teleports when its former pad is selected. Pads
supply position and yaw. The native pool still has one object per authored
pad, so exhaustion with many simultaneous carriers needs verification.

Manual Xbox build compiled. Compile-time checks cover the final 3600 ticks,
ties and exact bag thresholds. Offline checks compared original branches,
labels and cue IDs and checked the compiled diagnostic. Countdown sound,
HUD timing, simultaneous deliveries, bag pickup and radar behavior remain
unverified in play. No runtime measurements were taken.

## Build 120 Knockout live objects and carrier radar

Supersedes build 119's pool assumption. pickupPropTick at 0x26aa38
preserves bit 0 while attaching a bag. propDropBagOnDrop at 0x26b3b0
clears it on Knockout delivery. gmKnockOutTick counts that bit before
decrementing the spawn delay, so two carried or loose bags stop the clock.
The native pool now holds two objects independently of up to twenty pads.
A carried bag frees its pad but keeps its object. An occupied pad search
that wraps with no free location retries next update.

hudRadarGfx checks the same bit for BagTag and Knockout. Project carried
bags at the carrier's feet on the objective blink phase. The radar log
counts carrier sources before per-view projection. Exact attachment offset,
blink visibility and pickup, drop and delivery timing remain unverified.

Manual Xbox build compiled. Offline checks found 139 authored pads across
18 Arcade maps, 137 usable under knockoutSetup's limit at 0x21da78.
Map a18 has 22 entries. Checked masks, delay, blink and compiled diagnostic.
No game launch or runtime measurements.

## Build 121 Carried objective models

The ground object disappeared on pickup and the carried renderer only
submitted weapons. pickupPropTick at 0x26aa74 attaches to joint 6.
propNewPickup assigns type 0x40 and propAttachUpdate selects its own
ZXY transform at 0x270090. Use the actual pickup mesh on the left hand
of a visible carrier. The right socket can still carry the active gun.
Use the full objective model independently of gun flash visibility.
Reserve its layer ranges with the other carried models at match load.
The foreground log counts planned bag attachments separately from pairs.

The manual Xbox build compiled. Offline checks matched the joint offset,
type, translation and rotation constants and located 16 objective meshes
with draws. Actual alignment, transitions, lighting, memory and frame
cost remain unverified. No game launch. The death audit also found that
playerTick at 0x283420 requests a type 5 spawn which calls propNewCorpse.
The native respawn still reuses the actor without a separate corpse.

## Build 122 Frozen death poses and respawn fade

playerTick requests a type 5 spawn on Activate. dying makes the same
request for visible enemies. propNewCorpse copies matrices independently
of the live character. Save the death pose before reusing the slot, keep
its appearance and lighting, and exclude it from collisions and scoring.
Fixed Story guards now finish their death clip and leave the render list.
Wave members release their slot independently of the visible fade.

spawnfxTick reads 5 seconds at 0x36c21c and scales it by 0.2 for three or
four local players or multiple rooms intersecting the 0.85 unit bounds.
The Xbox actor shader uses the unused alpha channel in c27 and the existing
transparent pass. Opaque and translucent ranges keep their original draws.
The native pool reserves 14 independent snapshots. The original shares
14 spawn slots across effect types, so saturation can differ. Timesplitters.log
records creations, short fades and missed allocations in the death report.

The manual Xbox build compiled. Compile-time checks cover both lifetimes
and alpha endpoints. Offline checks compared the timing tables, thresholds,
spawn sites and compiled shader bytes in the XBE. No runtime measurements.
Verify fade order, actor lighting, room boundaries, freeze timing, transitions
during respawn, pool pressure and stock-memory headroom during gameplay.

## Build 123 Character arrivals, sound and action timing

playerSetStartPos excludes Story players. spawn checks room visibility
for enemies. chrNew identifies special Story classes by the original
character before costume substitutions. specialfxGetBestSpawnType takes
the simple style in three and four player games. The other layouts use
the original thresholds against native wall segments and an upward
collision query. The collision mesh and random sequence can differ.

Use the five spawnfxTick fade curves and enemyTick delays, halved in
Last Stand and Story for bot decisions, movement and attacks. Local
controls remain available. The alpha pass now preserves both attached
hand draws when moving an actor's opaque range. Character arrivals and
corpses compete for 14 slots. The spawn log reports style totals, bot
ticks withheld and allocation failures. Preload positional cue 213
(48,048 samples) and play it at the spawn point.

The manual build compiled. Offline checks covered the original dispatch,
durations, class IDs, audio payload and compiled diagnostic. The separate
ring, sphere, planet and blast visuals and their random draws are still
missing. Pickup effects do not yet compete for the shared slots. Check
spawn timing, held item opacity, spatial audio, opening match behavior,
memory and frame times in play. No runtime measurements.

## Build 124 Character arrival geometry

specialfxPreload references models 294 through 307. The installer checks
all thirteen drawable meshes, their transparent draws and textures 786
through 789. Model 295 is an empty anchor. Reuse the converted meshes and
the native rigid draw path. A separate clock at the spawn position keeps
the effect alive after the body fade. Each pose is shared across cameras.
Three and four player Arcade games select only the ring meshes.

Use ringspawnPropTick's 0.9 horizontal scale, the four quarter-turn sphere
pieces, staggered blasts with a delayed rotating shell and three delayed
planet columns. The spawn diagnostic records live, placed and dropped
pieces. The native pool limits mesh instances independently of particle
groups. Clock offsets, draw keys and the manual XBE passed offline checks.

Still missing the particle systems around the meshes, the planet glow,
animated planet vertex colors and exact original random consumption.
Confirm the orientation, phase, color, room clipping, texture mapping,
memory budget and runtime cost in play. No game was launched.

## Build 125 planet column colors

Both planet arrival styles choose one of three original gradients per
column. The two endpoint alpha waves use separate clocks. The native
draw shares a fenced packet between views and keeps the resident mesh
immutable. The spawn log reports prepared column frames per gradient.
The installer checks the two endpoint heights and draw sizes.

The manual Xbox build and offline checks passed for the installed column,
the source gradient table, fade constants and diagnostic marker. No game
was launched. Verify the negative part of the alpha cycle, blending,
split-screen replay and cost in motion. The glow, surrounding particles
and exact random sequence remain open.

## Build 126 planet spawn particles

Arrival style 1 now creates three manual particle groups interleaved with
the gradient choices. Style 2 keeps the columns alone. The native pool
uses the original player-scaled count, scatter, alternating rotation,
contraction, growth and 138-tick fade clock. Its additive glow draws
share world positions and packets between cameras. The planet diagnostic
counts groups, sprites and submitted sprite views.

The Xbox build and offline comparisons covered manual definition 9, the
glow texture, spin directions, fade and size constants and log marker.
No runtime evidence yet for depth, rotation, occlusion, frame pacing or
random sequence parity. Model 295 is a separate empty anchor whose
visible contribution remains unconfirmed. Other arrival styles still
need their own particle behavior.

## Build 127 ring and sphere particles

The ring arrival now emits two counter-rotating groups, one with
randomized colors and one with a fixed star tint. Each starts with 20,
10 or 5 sprites for one, two or three-plus views. The sphere uses a
single expanding cloud. Both use the existing native particle pool,
shared additive draws and the original player-count scaling. The blast
and delayed shell dispatches create props without manual groups.
Timesplitters.log counts ring and sphere groups and submitted quads.

The manual XBE compiled. Offline checks covered dispatch, definitions
10 through 12, texture names, tint constants, scatter, timings and log
markers. Check color, orientation, depth, random sequence, pool pressure
and split-screen cost in play. No runtime verification yet.

## Build 128 multiplayer menu text

The installed font gives the Setup Controls heading with both hints
382 pixels in a 312-pixel sign-on panel. The smaller original font
uses 290. A 30-character name can reach 570 even with that font.
Sign-on, keyboard commands, deletion, character selection, bot and
weapon columns and in-game panels now account for the visible glyph
edge as well as advance width. Use the compact atlas when needed and
scale only the local text geometry if it still exceeds the available
space. Keep names clear of the scrollbar and dim their full row.

The manual Xbox build compiled. An offline model checked 255 strings
at six limits with the installed metrics. The panel and HUD logs count
fitted labels. Actual readability, outlines, vertical alignment and
split-screen navigation at both resolutions remain unverified.

## Build 129 pickup returns

propMakeVisible at 0x273b5c checks visibility before choosing a color
and requesting type 6. The Xbox collection path already emitted that
choice after 900 ticks but discarded it. A visible return now competes
with character arrivals and corpses for the 14 slots, plays positional
cue 214 and emits the expanding star pattern from manual group 16.
Offscreen returns and the Knockout bag event skip this path. The pickup
remains collectible through the cubic fade. The room overlap test uses
native bounds and can differ at portals. The slot expires after four
seconds independently of the 210-tick particle clock.

Spinning models retain their opacity through pose updates. Plain and
reflective parts now follow the lit shader's alpha convention. The
compiled resident programs fill 136 of 136 NV2A instruction slots.
Offline checks covered the linked programs, cue payload (43,064 samples),
dispatch, fade constants and particle definition. The pickupFX log counts
groups and submitted quads. Confirm collection during the fade, sound
position, portal visibility, other model opacity, slot pressure, random
sequence and performance at both resolutions in play.

## Build 130 - damage and death audio

Reconvert levels for voices.xvc. The installer preserves the weighted pain
and death lists for all 80 characters. Accepted damage includes fully
absorbed hits. Punches also select an immediate impact from 207 through 210.
Direct contacts use their collision point. Other hits use the victim's feet.
The shared pain timer requires more than 60 ticks. Fatal hits bypass the
timer and both paths request playback 20 unpaused ticks later.

The 794 distinct voice clips total 28,661,192 PCM bytes. A worker reads
only selected clips into ten slots shared by pending and active lines
(about 873 KB plus a 32 KiB stack, outside the scene preload budget).
The dialogue log counts queued, played, late, dropped and failed reads.
Offline checks matched all 80 lists against the original, checked sample
payloads and timing constants and found the diagnostics in the manual XBE.

Verify cold reads, slot pressure, voice stealing, delay, pause, positioning,
random sequence, mix and frame cost on target at both resolutions. Check
direct deaths outside the damage path separately. Hit reaction animation
and the conditional cue 217 branch still need review.

## Build 131 - protection after spawn

chrNew and playerRespawn call chrRespawn, which sets 2.5 seconds at
0x288080. propDamage bypasses protection in modes 6 and 7 and on forced
hits with bit 2 set. The ordinary attack, glass, bullet and gun callers
pass zero. The blast path passes zero or one. Native ordinary damage now
blocks for 150 simulation ticks at initial placement and on respawn in
modes 0 through 5, with cue 217 at the victim and a protectedHits counter.
Direct fall paths remain separate. The existing AI check above four
seconds stays inactive for this timer.

Team bodies blend the chrPropTick pulse into ambient RGB once per actor,
using the native team order. Untagged players receive no team tint.
Offline checks covered the timer, mode, sound, pulse and color constants,
the 14,784 sample payload and the linked log field. Verify first and last
protected frames, team mapping, unteamed appearances, weapon lighting,
audio, score attribution and four-player frame times in play. The
separate animHitReact write of 0.3 at prop offset 0xC8 needs tracing.

## Build 132 - character hit reaction

propDamage starts animHitReact for accepted damage classes below 8,
before armour absorption. The shared motion pose now rotates channels
2 and 11 around local Z after blending and before evaluating children.
The 18-tick reaction uses a 20 degree linear decay and a 17 degree
reversal with a cubic tail. Repeat hits restart the timer. Death retains
the overlay and respawn clears it. Collision samples taken before a hit
are refreshed in place for display after the last simulation step.
The contacts log counts hitReactions.

Offline checks matched the binding jump table and both channels against
all 66 articulated character models and their converted rigs. The single
joint chr80 model has no matching channels. Checks compared both curves
with the original constants over 18 ticks. Verify direction, same-frame
timing, attached weapons, repeat hits, lethal transitions, collision and
cost at both resolutions in play. The new timer advances with unpaused
simulation even when a character is outside all views.

## Build 133 - crouch and death camera height

playerTick reads the two movement axes before acceleration. An idle crouch
targets 0.9 units above the feet, a moving crouch 1.3 and standing 1.7.
The normal and sight layouts share the same filtered input and eye easing.
Death state 4 clears crouch. The death camera carries the current height
and vertical offset into playerDeathView's inset update, which approaches
standing height by 1/35 of the difference and caps the inset at the
one-unit eye floor. Each view advances once per unpaused simulation tick.
Self kills can trigger a search. A missing attacker leaves the view alone
and unsuccessful searches retain the old target.

Offline checks covered 80 sets of dimensions, the original branch and
smoothing constants, nine height/offset trajectories and the idleCrouchTicks,
movingCrouchTicks and lowEyeTicks diagnostics. Confirm muzzle alignment,
camera clipping, collisions, crouch transitions, deaths on steps and
simultaneous respawns in play. Native sight lines still use the room
collision query. Dynamic prop filtering and horizontal death animation
motion relative to the camera need further comparison.

## Build 134 - unlock announcements

Replaces the generic two-second list with the original category notices
in getNextGoodieString order. Multiple unlocks in the same category
share an announcement. Individual availability records remain intact.
The first controller assigned to the match uses A to skip the entrance,
acknowledge the settled notice or skip the exit. An early press cannot
dismiss a second phase. The branch at 0x240d6c reloads the existing
clock, so a settled notice now waits indefinitely for acknowledgement.
Reconnection suspends the animation. The reward log records the category
and requested sound, with audio failures counted by the front end.

The reward page uses cue 145, a moving highlight on both logo halves,
font 4, eight offset copies of the message and the Xbox A prompt.
The animation advances two units per display refresh. The shimmer uses
native additive blending. Verify its brightness and phase, text contrast,
timing, audio, consecutive awards and the subsequent update/save flow.
Offline checks covered all seven linked messages, font dimensions, timing
and hold instructions, the 30,996-sample cue and front-end preload size.

## Build 135 - preserve pending results through controller loss

The generic reconnect path could reset every sign-on before the update
page if a controller was lost during unlock notices. The first connected
signed-in seat now acknowledges shared notices and a change of controller
consumes the input edge. With all seats absent the notices wait. Reconnect
shortcuts cannot sign out players with an outstanding update. Each save
still requires that seat's own port. The explicit absent-seat skip now
requires the matching prompt to have been displayed first.

Reserve each snapshot before loading a playable level. Validate all seats
before staging, retain declined baselines across retries, and exclude
unused reservations from settings writes and sign-out. An unsuccessful
result write restores the previous settings dirty flag. No on-disk format
change. The rewardInput log uses one-based physical ports and seats,
with zero for absent or none.

Compile-time checks cover all 16 connection masks with reordered ports.
An offline decision model checked 69,904 two-match sequences for one to
four seats. It does not execute Xbox storage calls. Verify reconnects,
failed saves, retries, later settings changes and actual persistence across
relaunch. Reservation failure stops match entry before gameplay.

## Build 136 - Story guard warnings

The previous decision loop acquired targets independently. Restore
enemyInformOthers (0x2cb908) on waking and on surviving player damage to
ordinary active pursuit or patrol guards. A listener must be sleeping or
patrolling and allow warnings. Use squared feet distance below 36 or
follow the room graph at a 1.6-unit eye offset. Hand off the current player
without another broadcast and preserve the ambush origin. Patrols returning
to their routes can hear another warning. Play the caller's activation
sound (0x2cb5b8), with 20 ticks of delay for characters 78 and 79.
The storyAlert log counts broadcasts and recipients by hearing path.

Compile-time checks cover the radius boundary and placement filters.
Offline checks matched source constants and three non-looping samples.
Native roles approximate the original state mask. Hit targeting uses the
attacker directly and still needs co-op target selection verification.
Check live patrol interruption, room transitions, warning overlap, dialogue
capacity, attack-only calls and ambush timing. No runtime results yet.

## Build 137 - Story co-op target selection and attack calls

Previously each decision replaced the hit or warning target with the nearest
visible player. Use suggestTarget (0x2c5e68) on a first-player hit proposal
or target death. Prefer the first active objective carrier, otherwise use
squared feet distance with ties in seat order. Preserve second-player hits
and warning handoffs. An exposed guard updates its firing goal on target
death. With no active players the native guard stops targeting until it can
acquire a living player, instead of ranking inactive bodies as a fallback.

For pursuit and patrol transitions into attack, request the activation cue
once after more than five seconds without firing (attack 0x2c1c6c).
storyTarget counts carrier and distance picks, redirections and attack
call requests. The latter do not prove audible playback.

Compile-time cases cover inactive carriers, vertical distance, ties, first
carrier order and the timer boundary. Offline checks matched original Story
branches, hit and warning reasons, timer fields and the XBE log marker.
Still verify co-op handoffs, pursuit behind cover, attack calls and returns
to patrol. Initial detection still uses native vision. Other original
retarget events and non-firing timer resets need further comparison.

## Build 138 - Story guard perception

enemyGetTargetPad reads the current actor waypoint. Keep followActor
for pursuit. The previous four-unit facing exception let sleeping guards
see behind themselves and ignored projectile noise entirely.

Use checkInFront's normalized direction test with chrRespawn class
thresholds. For ordinary sleeping posts, test visibility first, then
awareOfTarget's per-player projectile position and finally strict
two-unit feet proximity. Placement option 1 disables projectile hearing.
Use the 20 original squared radii at 0x381fa8 and gunTick's 0.6-second
window. Reset on spawn and use an expired record rather than treating
world origin as a sound. Move the fire timer reset into emit so AI shots
also restart the attack call clock. storyWake logs each detection reason.

Offline checks matched the original radius table, timer, placement bit,
class thresholds, contact writes and XBE log marker. Compile-time checks
cover boundaries. Ambush and pillar detection still use separate logic.
Verify co-op shooter attribution, projectile endpoints, blast contacts,
visibility around cover, hearing through doors and shot timing in play.
No performance or gameplay results from this build yet.

## Build 139 - Directional input across menu transitions

MenuInput used held directions after controller replacement and accumulated
repeat ticks while a seat was playing. A movement stick could therefore
scroll a pause tab without a new menu gesture. Clear repeat state outside
that seat's menu and after disconnect. Seed front-end and results input
from the previous physical sample. Require release of held directions and
both left-stick axes within the quarter range before accepting movement
again. Preserve fresh button presses, including Start and Back. The pause
entry log includes heldDirections as a seat mask.

Compile-time checks exercise each direction, independent ports, neutral
and repeat boundaries, pause entry and all 16 reset subsets with extra
buttons. Offline checks matched frontControlsTick thresholds, the 138-tick
opening gate, 5400-tick idle timer, pump timing and manual XBE markers.
The handoff uses the original neutral threshold as a native reconnect
rule. Hardware shoulder mapping, dashboard return, held movement during
pause, normal title progression and visible recoil still need live checks.

## Build 140 - Character selection weapons

Previews previously drew the actor and stage alone. Use animTick's
handgun and long gun assignments for the ten armed preview characters.
Seven share their weapon across idle and ready. Three equip on confirmation,
including character 58's second weapon after two seconds. Use the gameplay
socket and lighting transforms for both hands. Submit muzzle parts only
inside the action windows for clips 695, 674 and 667. previewProps counts
armed views, paired views and flash submissions when previews retire.

The installer checks the seven two-part meshes and their root and flash
draws. All 64 converted actors plus the stage and shared guns require
5,795,840 mesh bytes and 2,936,832 packed texture bytes by offline layout.
These fit the 6 MiB and 4 MiB limits respectively. The manual XBE compiled
and the catalog checks passed. No asset conversion change was required.

Confirm socket alignment, reveal timing, flash phase relative to the menu
clock, transparency and simultaneous selection on screen. Character 29's
separate stage object and the animated props for classes 3 and 4 remain
outstanding. No runtime performance, visual or audio results yet.

## Build 141 - Selection stage accessories

The previous preview left out props animated independently from the actor.
Match the selection table to confirmation clips and use the eight referenced
motion sets from 0x353620. Eleven characters share fourteen rigid tracks.
Use a separate stationary set piece for character 29. Keep the actor's
horizontal motion for these paired performances. Reset both clocks on
cancellation and confirmation, and use the actor's phase for the exit.
Clip 627 retires its accessory at the original 5.983333-second threshold.
The stageProps diagnostic counts submissions in each phase.

The installer now validates these nine mesh entries and fourteen clips.
Offline checks compared all 64 assignments, checked the timing and finite
transforms of 6,143 keys, and calculated full selection residency of
5,963,776 mesh bytes, 3,022,848 texture bytes and 4,496,208 motion bytes.
The manual XBE compiled. Existing converted assets suffice.

Still verify screen placement, depth, root movement and actor-to-prop
alignment including the original per-character stage offsets. The local
camera interprets character 29's 1.9 depth relative to a 2.3 stage origin.
Check visibility transitions, sound sync, cancellation, split-screen
clipping and live memory use. No emulator or hardware run yet.

## Build 142 character browsing

Each seat moves its own stage, swaps the character at the outer edge and
returns to center. The timing follows fxSelectCharTick and uses the physical
port's held directions for continued scrolling. chrplayer_pageTick queues
accept during arrival. Here a queued selection takes precedence over further
scrolling at center. The host still needs a fresh press to launch.
Preview motion retains authored root travel and uses the character offsets
from tlhAdjustChrPosition. The temporary arrival spin is gone.

The normal Xbox build compiled with checks for separate seats, tick wrap,
held movement, release, cancellation and queued selection. Offline checks
covered 6,143 prop keys and the carousel log marker in the XBE. No runtime
test yet. Check direction, framing, clipping, root motion, repeated selection
and sound against the original, including held direction plus accept and
reconnect during motion. The camera remains fixed during the slide.

## Build 143 head removal, Challenge targets and lifetime records

propDamage at 0x271df8 checks headPropNew success before crediting
statistics 23 and 24. Use a successful separation once per life, including
surviving victims, with an unarmed subset. Challenge metric 7 reads stat
23 for player one. Counting lethal head contacts instead could credit
a failed separation and miss a successful one. The HUD and condition
now share that player's round total. chrNew class 1 forces death after
separation in Story, flag 0x100 encounters and level 8 Last Stand.
Class 2 kills credit TimeSplitters dispatched per StatsKillMade.

View Statistics now uses six sheets. Show heads shot off and punched
off separately and display dispatched enemies on Story only. TSND adds
576 bytes after the TSNC team array for 16 profiles and three categories.
Old saves start these counters at zero. The same snapshot exchange covers
decline, retry, unrelated writes, deletion and sign-out. The combat log
reports each player's round increments.

The manual XBE compiled. Offline checks modeled migration, checksum
coverage of all 48 records and checked the installed opponents, head
models and stat 23 targets of 50, 30 and 40. Verify timing, damage,
unarmed hits, scoring, menu text fit and save/reload with actual play.
The native separation still depends on joint and room availability.
No emulator or hardware run.

## Build 144 split-screen tracer origins

playerFireShots at 0x28e91c uses marker zero on the carried model.
gunFire at 0x29096c and 0x290a6c separates the firing player's view
from the other cameras for tracers and energy pulses. The native port
previously showed the camera gun origin in every view.

Install levels/barrels.xbr with the XBE. The installer converts the
carried markers to a 400-byte table. Sample the firing hand's socket
once per release, sharing it across pellets. Advance the visual offset
with the projectile. Cull each lane using its own start and end, and
share the observer packet between cameras. Collision, aiming and timing
remain on the existing simulation ray. Bot visuals also use the socket,
while bot collision still starts from the existing eye-height estimate.
The lineStream diagnostic counts personal and carried draws.

The manual XBE compiled. Offline validation compared all 25 applicable
choices to the object archive, checked the other eight entries were zero,
and modeled 128 shooter, player count and visibility combinations.
Check visual alignment in both hands, occlusion at walls, weapon swaps,
paused frames, pose residency and four-player frame intervals in play.
The marker change does not establish the cause of a persistent flash.
No hardware or emulator run.

## Build 145 - Arcade setup

The native rule editor now checks for starts belonging to two distinct
teams on custom maps before opening character selection. This follows
checkOkToGo at 0x235890. The start mask is separate from paired bases.
Team BagTag and Deathmatch can disable team starts. The shorter warning
focuses that option when present. Capture and Knockout still require bases.

Left and right change fields. A opens an editor or selects GO. Start can
advance from a field. The existing directional repeat now uses held time
to raise numeric steps every 32 ticks, clamped at 0 and 120 minutes or
1,000,000 points, following frontControlsTick, menutick and gvSetValue.
The options log includes peak step and custom start mask.

The manual XBE compiled with checks for 384 team, mode and mask cases,
direction changes, tick rollover and bounds. Offline checks found the
warning and diagnostics in the XBE. Verify warning layout, held input,
team assignment and spawn positions in play. No game launch or FPS claim.

## Build 146 - Opposing teams

checkAllowedTeams (0x2353e8) and countBots (0x235590) filter the roster
by allowed starts. Custom team Deathmatch and BagTag now use the same
start mask for player selection, bot availability and match setup when
team starts are enabled. Capture and Knockout still need matching bases.

selectableTeam (0x235608) and onlyoneselectableteam (0x235710) require
opposition when the last player chooses. Native selection uses active
bots and ready seats, recalculates after a player backs out, and skips
the picker for a forced choice without saving that assignment. The
selection log records available teams and active bot teams.

Manual XBE compile-time checks cover masks and seat transitions. The
offline model checked 2,989 last-seat cases and the staged catalogue
covered all 18 arenas. Pending in play are simultaneous team browsing
(the native code treats browsing as undecided), cancellation, profile
persistence, spawns and objective behavior. No runtime measurements.

## Build 147 - Reload mechanisms

The original resetPlayerGunReload at 0x291070 clears both lever angles,
the spent count, shot timer and ejection state. The previous native path
only refilled the drum and unloaded spent revolver cases. Both levers on
weapon 22 have a return multiplier of 1 for both triggers. They can stay
open through the next shot without an explicit reset.

Each hand now resets independently after spent case ejection at the
transition in gunUpdate at 0x293404, or both break-action transitions
at 0x293628 and 0x293724. Existing recoil and trigger cooldown are
preserved. The reload log counts per-hand resets and lever returns.

Manual XBE compiler assertions cover timing, hand isolation and partial
drums. Offline checks compared transition thresholds against the supplied
data. Verify lever motion over multiple shots, pump ejection, reloads,
rumble and recoil in play. No runtime test or confirmed flash diagnosis.

## Build 148 - Zoomed weapon visibility

gunGfx at 0x2949fc skips first-person gun rendering below 13.5 degrees
of current field of view. playerTick at 0x28178c approaches the target
by two degrees per tick. Use the interpolated value per camera and keep
the reticle, shot simulation, sound and other players' carried meshes
independent. The zoom log counts hidden views by seat and hidden shot
views. The previous renderer showed the gun throughout magnification.

gunUpdate installs zoom when the raise completes at 0x2934b8. The
native sight now stays at the unarmed setting through draw and raise,
then uses the new weapon default if aim is held. The previous sight
remains active during lowering.

Manual XBE compile-time checks cover the cutoff and weapon phases.
Compared all 33 zoom pairs across 31 catalogs with the supplied data.
Only choices 6 and 17 reach the cutoff. The mesh audit found no other
translucent draws sharing a first-person muzzle pass. Verify switching
while aiming, reticle alignment, firing, recoil and flash duration in
each viewport in play. This does not explain persistent unzoomed flashes.
No game launch.

## Build 149 - Manual sight convergence

playerTick at 0x2817fc enables the sight ray in manual aim. At 0x283aa0
the eye ray supplies a contact to 0x340. playerFireShots at 0x28ed24
uses that point to normalize the vector from the firing hand before
adding spread. The earlier native path applied the eye direction at
the barrel, leaving a lateral and vertical offset at close range.

Resolve the manual ray once per releasing hand, before pellet scatter.
Clip it against the Xbox collision world, then use the same posed actor
triangles and defense contacts as projectile flight. The firing hand
still checks nearby cover and the projectile still resolves its own
damage. Empty space retains the original off-centre vector. Hip fire
and automatic target selection keep their independent behavior.

The Xbox path uses the camera far plane as its bound and queries on
release. The original runs a portal and prop query every aiming tick
with an effectively unbounded ray. Converted scenery and moving actors
may yield different contacts. The sight log splits manual queries by
actor, defense, surface and miss.

The manual build compiled. An offline model checked 30,000 idealized
unscattered intersections at two aspects, all ten seat layouts, six
zoom levels, five depths, both hands and 25 reticle positions. This
does not exercise gameplay collision. Verify contact through glass,
close cover, moving targets, scatter, delayed releases and simultaneous
four-player shots at both resolutions. No launch or timing claim.

## Build 150 - Opponent tables and round pages

The original in-game menu reads both directions of the kill table and
omits zero rows. Pause and results now show Killed By and Kills Against
for each local player, including bots as opponents. Each seat has its own
paging and retains counts across respawns. Only the four local rows and
columns of the 18-slot table are stored. The results log reports distinct
victim and attacker counts per seat.

Story, Last Stand and Challenge omit opponent pages and awards. Challenge
omits generic statistics and uses the original 27-entry menu dispatch
and display-rank flag for Scores. Team and time formatting follow the
underlying rules. Escort and Last Stand results use the outcome page
instead of a second scores page. Their pause screens still use generic
rankings. Exact layouts, scrolling, self and friendly kills, and navigation
with multiple controllers need live comparison.

The Xbox build compiled with static checks for direction, ordering, empty
rows and mode visibility. Offline checks compared all 27 original entries
and the 12 ranked scenarios with the converted catalog. No launch or
performance measurement.

## Build 151 - Seven combat and pickup awards

StatsCalcMedals selects the first leader above five head removals or
three unarmed removals. Both totals include punches. Betrayer requires
20 friendly contacts. Count same-team attacks even with team damage
disabled, as in propDamage at 0x272228. Keep spawn protection and the
existing damage decision independent of the tally.

Successful health and armor pickups now count for humans and bots.
The first leader needs four health or three armor pickups. Only after
that threshold and more than two minutes can players who collected
none qualify for the corresponding missed-pickup award. Existing award
draws, lifetime bits and profile writes consume the additional entries.
The awards log includes friendly hits and both pickup totals.

Manual Xbox compilation checked threshold boundaries, ties and timing.
Offline checks compared the seven names in the executable with the
original strings and checked the threshold constants. Verify actual
contact attribution, award draws and persistence in play. Other award
rules including Maniac (hits on bodies after death) remain incomplete.
No runtime or performance claim.

## Build 152 - Direct hits during the death animation

propDamage handles type 8 characters at 0x271aa0. It credits contact
and body part before the zero-health return. For an armed attacker
against a character outside class 1 it also adds stat 12 at 0x271f68.
propNewCorpse instead creates type 0x1000. The native movement grid
removed an actor immediately on death, losing these direct contacts.

Maintain a separate mask for characters in their death animation. Merge
it with the grid for direct shots and manual sight only. Keep movement,
auto aim, explosives and disconnected fading bodies independent. Later
pellets in a tick can hit the same target without another kill or damage.
The pose sampled before a fatal hit is reused until the final pose update
for that tick. The stats log now includes fallenHits.

StatsCalc divides stat 12 by connected shots. StatsCalcMedals selects
the first local maximum and requires over 30 shots fired and a ratio
above 10 percent for Maniac. The Xbox build checked boundaries and hit
accounting at compile time. Offline checks matched the original constants
and the new executable labels. Verify occlusion, simultaneous pellets,
the transition to a fading body and the award in play. No launch or
timing result.

## Build 153 - MapMaker text entry and Arcade display

mmenterdesc_pageTick passes a 127-character limit to stringeditStart
at 0x24cd20. arcade_pageDraw reads the loaded name and description at
0x23ad08. The Xbox build discarded names on every save and never showed
the description. Map Settings now shares the sign-on keyboard and accepts
a name of up to 31 characters and a description of up to 127. Cancel
discards the keyboard draft. Start in Settings applies all fields as
one undoable change. Save retains the existing slot format, verification
and overwrite prompt. Diagnostics report lengths only.

The Xbox name field in Settings is a native adaptation of the file
naming flow. The Arcade selector shows MapMaker, the selected map name
and up to four compact rows above the available modes. This layout
differs from the original fixed text box. Check long names, spacing,
sign-on input, undo, cancellation, slot replacement, reload and Arcade
navigation on the console. The manual Xbox build compiled with keyboard
and buffer boundary checks. Offline checks covered ten converted headers
and 5,632 modeled text layouts. No launch or performance result.

## Build 154 - Menu stick response and custom weapon motion

frontControlsTick reads joyGetAxis, then compares against half travel.
All four original input records have a quarter-range centre zone. The
menu previously compared raw samples directly. Apply the same rescaling
as gameplay before the half-travel check. The Xbox reconnect rule still
requires centring within a quarter of raw travel. Digital edges, repeat
timing and the physical reset chord are unchanged.

playerTick samples sight turn at 0x281444 and normal turn at 0x28197c.
During hip fire, horizontal weapon motion uses the former while camera
yaw uses the latter. Retain normal vertical look and the independent
manual sight response. The look log counts ticks with distinct horizontal
bindings and differing stick values outside manual aim. Tracking can
still override weapon motion.

The manual build checked all 256 normalized samples, digital combinations
and the four horizontal stick assignments at compile time. Offline checks
matched the controller records, menu thresholds, turn sources and gains.
Verify menu repeat, reconnect, custom layouts, hip fire, tracking, IGR
and manual aim with real controllers. No launch or performance result.

## Build 155 - Pause briefings

drawStoryNotCompleted shows the mission objective, elapsed time and
best time. The Story tab now uses the current difficulty and the signed-in
group's solo or co-op records. challenge_pageGfx reads the full briefing
instead of just the numeric target. Draw the original title and up to
five authored lines in a panel bounded by the player's viewport.

drawLastStand selects objective 1131 for level 8 and 1132 elsewhere.
The installer converts these two strings to levels/stand.xbf (260 bytes).
Include the new file when updating the console. Last Stand reads it
before starting the match. Missing or invalid data returns to setup and
logs a failure. Other modes do not require that file at runtime.
The pause log includes mode and loaded objective length.

The manual Xbox build and offline installation checks passed. Compared
both records against the disc and checked line counts and lengths for all
27 Challenge entries. Two end with a trailing newline. Verify actual
wrapping, readability, time updates, controller prompts and co-op panel
placement on hardware. No runtime or frame timing result.

## Build 156 - Last Stand phases and mission results

The original enemyDie at 2c6e90 confirms ten points per Last Stand
kill. The phase handler at 2ccb38 and 2ccf48 skips dead players for
the opening notice and permits dead players to collect a completion
bonus only when bases exist. Use native actor activity after life and
objective updates. Log the most recent recipient bitmask in TS:stand.
Use the timed HUD channels for Phase and the two-line completion
notice, retiring the permanent wave banner. Match drawLastStand
(211e38) and drawEscortCompleted (211b30) result fields, removing
the added timer, kills and cause headings. Keep retry and quit input.

The Xbox build and offline installer checks passed. Disc labels
107-110, 455, 456, 458, 460 and 463 matched. Still verify actual
HUD timing, competing messages, dead versus respawning co-op scores,
retry transitions, audio and frame pacing in play.

## Build 157 - Insufficient secondary ammunition

gunPlayerFire at 28f090 resets the mechanism age. The partial reserve
branch at 28f1ac checks the six-tick click cooldown and clears the cycle
flag even if sound is suppressed. gunReload at 28dc14 checks that flag
before starting the next reload. The native code previously used the
magazine dry-fire path and could leave a cycle queued after a failed
secondary shot. Preserve the remaining ammunition and existing slide
motion. Count audible requests in the reload log as reserveClicks.

The manual Xbox build passed the compile-time cooldown checks. Offline
checks found just one reserve-fed multi-round action among all 32
choices, weapon 8 secondary at three rounds per shot. Verify one and
two rounds remaining, trigger release, click audio, no reload, and a
subsequent primary shot in play. This change makes no claim about
visible recoil or the reported persistent flashes.

## Build 158 - Controller loss at restart

Setup already checks every assigned port. Results formerly accepted
player one's restart before sampling the other seats. A missing second
pad could therefore send both players into a fresh match and immediately
pause it. Keep tickRetryQuit's player-one ownership. Apply the native
setup connection requirement to restart and leave Quit available to the
connected host. A held A or an A edge on reconnection cannot restart.
Log restartReady alongside missingSeats. Ordinary Start readiness and
profile save ownership are unchanged.

The Xbox build compiled checks for missing seat masks across one to four
players, quit while another seat is absent, reconnect with A down and a
fresh restart. Offline checks found all three prompts and the diagnostic.
Check real pad replacement, result tabs, prompts and save transitions on
the console. This reconnect guard is an Xbox input decision.

## Build 159 - Movement medals

playerTick at 282938, 282948 and 282970 separates forward, backward
and absolute strafe movement before collision. Keep actual distance
(stat 46 in propUpdate at 269ea4) separate for Sloth, Most Frantic,
Most Manic and existing lifetime mileage. Include bots in the distance
average. StatsCalcMedals at 222b2c seeds a second sum with the first
average. Both slots 22 and 42 use that second result at 222c4c.
Use the original zero-forward rule for Backpeddler and Sidestepper.
Ledgehopper uses native falling seconds divided by round duration.
Skip award selection for Story, Last Stand and Challenge as at 221988.
The travel log reports each seat's movement and both distance means.

The Xbox compiler checked threshold and zero-denominator examples.
Offline checks matched six names, movement scales, award multipliers
and the two stores using the same result. The first check used the
base offset as the first store displacement. Checking the base setup
and both relative displacements separately passed. Verify walking
against walls, fall timing at ledges, bot paths, selection and saved
awards in play. Other medals remain incomplete. No runtime timing.

## Build 160 - Six more Arcade awards

gunTick at 294748 and 294788 counts next and previous button edges.
Weapons Expert requires the leading human to reach 15 presses. Dodger
uses the crouch share of the match multiplied by 15 (281f44, 222ee8).
StatsKillMade at 2210b4 records only lives ended by a death. At least
four participants including bots are required for Shortest Innings,
Longest Innings and Survivor. The latter two share the same leader
with a completed life over 25 seconds. No death leaves the minimum
unset. Use integer simulation ticks for life and crouch duration.

propDamage at 272634 reads the killer's manual sight state on the
lethal hit. Marksmanship checks the human with the most aimed kills
against four and a 30 percent share, both strict. Count source credits
before suicide and team filters, independently of scoreboard kills.
Keep the existing 48-slot selection and two-word lifetime format.
TS:innings records upper eligibility, life lengths, weapon cycles,
aimed kills, credits and crouch ticks.

Xbox compile-time checks covered duration, ratios and participant
boundaries. Offline checks matched names, thresholds and minimum
initialization. Verify tied scores, deaths and respawns, crouch, delayed
explosions, selection and save/reload in play. Integer tick comparisons
may differ from accumulated float seconds near exact thresholds.
Outstanding award slots include 20, 26, 27, 29-31 and 35-41.

## Build 161 - Opponent, weapon and standings awards

StatsCalcMedals at 2233f0 uses at least 20 kills and three entrants,
then divides kills by entrants as integers. Bully requires more than
three times that mean against one opponent. Victim requires over 20
deaths and a local attacker. Bully suppresses Victim. Most Peaceful
requires zero credited kills. Keep credit before suicide and team
filtering for all participants, including the Most Lethal comparison.

Use the weapon rank weighted by held time from 221bbc for Most
Outgunned, Underequipped and Best Equipped. Accumulate ticks times
100 minus rank, cancelling the common match duration and percentage
factors. Include bots without changing the profile weapon favorites.
Use zero relative strength for an empty field and apply the low
equipment rule without division by zero. Compare against actual award
draws near threshold boundaries, especially unarmed and switching time.

Unlucky to Lose uses the first entrant with the most time leading
who lost an individual match. Most Useless uses the last minimum
delivery count in Capture the Bag or KnockOut and requires below
average kill credits. Log weight, mean and lead ticks with TS:innings.

Manual Xbox compilation checked integer division and equipment
boundaries. Offline checks matched eight names, all 33 weapon ranks
and the original comparison constants. Actual bot use, tied leads,
profile bits, delivery attribution and result displays remain unverified.
Open slots are 20, 26, 27, 36 and 41.

## Build 162 - Straight-shot reflections and remaining Arcade awards

gunFire at 2907d4 initializes reflection probability from fire mode
offset 16. The installed field previously named delay was unused.
Reuse the same layout. bulletTick reflects conventional shots and
energy pulses at normal-bearing surfaces, offsets the new origin by
0.01, restarts the segment clock and preserves speed. Only conventional
shots square the probability and set the flag credited by propDamage
at 271c28. Pulses require squared speed of at least 0.5. Glass contact
disables reflection even when the pane stays intact. Re-enable the
shooter as a local collision candidate after 50 ms per segment.
Close muzzle obstructions and base contacts still terminate the shot.
Check those cases, reflected tracer placement, impact audio, shot pool
pressure and self-damage on hardware. No new catalog conversion needed.

Five conventional ricochet contacts qualify for Ricochet King.
Hoarder uses weapon collections per second relative to distance
travelled (pickupPropTick 26ae20 and StatsCalcMedals 222ac4).
Most Cowardly uses time visible to other local players. Reuse the
rotating playerAutoAimTick clear-sight result separately from its
mutable alignment score. Include local pairs when assistance is off
without applying assistance. Most Sneaky and Most Dishonorable also
require above-average kill credits. The shot and exposure logs record
reflections, glass suppression, sightings, collections and hits.

All 48 selection slots now have native rules. Xbox compile-time checks
cover reflection, speed, segment reset and award boundaries. Offline
checks matched 48 labels and 1,984 probability fields across 31 catalogs.
Verify the sampling phase, weapon pickup variants, eligibility, random
draws and persisted results in play. No live timing or fidelity claim.

## Build 163 weapon contact audio

Use bulletTick's immediate positional 404 for character contacts and
queue default ricochets 121 through 132 or pulse impacts 174 through
177 at the collision point. The ten pending slots count down 15 or 20
simulation ticks respectively. The impact log separates immediate,
queued, dispatched and rejected contacts. A dispatch is a playback
request and can still be culled or deduplicated by the mixer.

Offline checks found all 17 one-shots and the original default list.
Their padded PCM costs at most 416,000 bytes. Collection and preload
now share the active objective cue. Dropping unrelated objectives saves
at least 429,952 bytes in the ordinary match bank. Cue 223 shares data
with reward cue 145, which loads separately in the frontend.

Special surface tags are absent from native collision results. Tagged
contacts still use default audio instead of the original five-tick
material variants. Verify sound timing, pause behavior, slot reuse,
blocked muzzles and simultaneous shots in play. No runtime results.

## Build 164 room impact materials

Reconvert geometry with the matching installer before deploying this
XBE. XMS4 stores the original texture record's byte 12 in bits 24
through 30 of each room material word. Tile placement preserves this
field when resolving seals. The archive comparison against XMS3 found
7,073 tagged records across the archive and no changes outside the
version and tag bytes. Offline checks matched 17,304 non-glass room
draws to source materials and checked all 35 sound lists.

For line shots use the closest opaque triangle covering the contact
in the existing decal projection. Adjacent triangles receiving a
fragment cannot claim the sound just by overlapping the mark. Tagged
hits use a five-tick delay. Pulse and character rules are unchanged.
The impact log counts tagged contacts. Sample budget failures report
the resident bytes and next requested cue in Timesplitters.log.

This uses native decal receivers as the surface query. Seams, faces
outside the projection tolerance, transparent surfaces and moving
objects still need comparison in play. Some supplied cues including
403 are 56-sample silent entries. Peak extra padded samples for one
stock level were 338,176 bytes before other bank sharing. Combined
loadouts, custom maps and hardware playback remain unverified.

## Build 165 character gunfire

The native release path applied playerFireShots to both players and
opponents. gunChrFire at 0x28fde4 selects three pellets for ordinary
character shotguns, while local players retain six. Other ordinary
opponent weapons fire once. Keep player camera scatter, hand motion,
ammunition and impulses unchanged.

Apply the per-life aim error from chrRespawn and spawn. The same
skill roll controls Arcade recovery and shot dispersion. Story sentry
and window roles use the quarter multiplier from enemySnipe1 and
enemyWindow. Apply vertical and lateral scatter in gunChrFire order,
normalizing the preceding velocity for later pellets. Class 2 uses
one unit vector with independent three-axis jitter. Use the actor
location for positional fire audio. Log volleys and actual projectiles
separately in Timesplitters.log.

Xbox compile-time checks cover volley sizes, role multipliers and
velocity order. Offline checks matched type, speed and scatter for
1,984 actions in 31 catalogs. The original per-animation alignment
gates, target lead and posed NPC collision origin are still outstanding.
Verify the mapping of Story roles to active animation states, random
draw order, hit rates, paired weapons, respawns and mix in play.
No runtime performance or gameplay results.

## Build 166 carried weapons, movement and enemy aim

Reconvert levels/barrels.xbr with the matching installer. XBR2 adds
the full set of available carried markers and both stance flags for
each equipment choice. No other converted level files changed.

The previous locomotion selector used the unarmed clips for every
weapon. chrPropTick (26e098 through 26e8b8) and curAnim (215838)
select variants eleven clips apart. Use the ten stance families for
standing and crouched movement in both banks. Preserve stride phase
when changing pose and blend over 0.3 seconds. Use the local sight
and shared visibility results even with assistance disabled. Bots
select a stable variant according to their current engagement, weapon
flags and occupied hands. Special enemy classes still have separate
animation needs. The native engagement test approximates enemyTick.

gunChrFire (28f5a8 through 28f724) aims at a posed head minus 0.2,
or 0.4 above the feet for specified downhill shots beyond five units.
Use the carried weapon transform for NPC launch, cover and alignment
when a marker exists. Match the 0.98 direction test and original
X-only near exception at 28fc9c. Keep the local camera gun separate.
The stance log records use of each variant and the release checks.

Offline comparison checked the 33 flag records and barrel markers.
The 422-clip superset uses 4,454,336 padded bytes. The first key of
36 raised idle, forward walk and run clips put the right barrel within
the alignment gate for a forward target. These checks do not establish
in-play posture, combined memory residency or cost. Verify both hands,
cover, stairs, large height differences, changing stance during a stride
and firing after a respawn. Offscreen combat, special animation gates,
unmarked throws and enemy targeting during scripted attacks still need
comparison. No general target prediction was evident in the ordinary
posed-target branch. No Xbox or emulator session ran.

## Build 167 - Character fire and offscreen damage

The native character fire path now uses per-hand press intervals without
player magazine transfers or automatic weapon changes. Following gunChrFire
(0x28f384 through 0x28f5a4), an unseen NPC target receives direct contacts
outside story mode. Each volley uses the chosen fire mode, skill and roster
attenuation from gameRestart and spawn. It creates no projectile, muzzle
flash or gunshot. Story skips these contacts. Local players, visible NPCs
and defence objectives retain physical shots. Timesplitters.log records
[TS:offscreen] totals for volleys, contacts, accepted hits and story skips.

The previous scene's final camera mask approximates original visibility.
New and respawned actors start visible. The separate original flag 0x80,
dual-hand scheduling, scripted attacks and exact sight gates still need
comparison. The ordinary Xbox build compiled. Offline checks covered
damage extremes, volley sizes, original constants and the diagnostic
marker. No game was launched. Check transitions between cameras, match
balance, audio and performance on hardware before claiming parity.

## Build 168 - Independent NPC trigger checks

enemyGunUpdate checks the right hand first and can also release the left
on the same tick. The ordinary movement path now uses animMake's firing
permissions (0x218628 through 0x2187c4 and subsequent clip overrides).
Each hand checks its own press interval and barrel clearance. The unseen
pair path remains right-only. Player trigger selection is unchanged.
The npcFire log distinguishes pose waits, left and paired attempts from
emitted projectiles.

An offline comparison of the two movement banks including 80 individual
overrides found 176 clips with neither hand enabled, 192 right-only and
72 permitting both hands. Compile-time checks cover cooldown boundaries,
one occupied hand and transition clips. The ordinary XBE compiled and
passed installer checks. No launch. Verify simultaneous muzzle effects,
sound, blend timing and cover in play. Special movement and scripted
poses still use a right-hand approximation. Burst limits and the original
class-specific early return after a right-hand shot remain open.

## Build 169 - Wall ambush bursts and reaction time

Both story wall ambushes now request fire as the outward clip crosses
86 percent. The guard stays exposed until the right-hand attempts run
out or the target is lost. The count comes from the original weapon
records at 0x380920, consumed at the press interval even if the barrel
fails alignment. The returning clip has no fire request. The storyMotion
log counts wall bursts and attempts separately from actual projectiles.

Ordinary acquisition now compares elapsed sight time to a fresh sample
as in attack and enemyReactTime. Story uses difficulty (0.5 to 1 second,
0.2 to 0.4 or 0.1 to 0.2). Multiplayer uses the five skill ranges.
The native sight test starts the clock, so acquisition timing still
depends on differences in visibility and AI state transitions.

Offline checks matched all 26 weapon counts and the 26 wall posts in
the converted cast. Those guards use bursts of 2, 3, 6 or 10 attempts.
Both outward clips last 1.25 seconds. The ordinary XBE compiled and
passed installer checks. No launch. Verify muzzle clearance, target
loss, repeat ambushes, firing audio and return to cover in play.
Other scripts, including window and crouch attacks, still need their
own request and release rules. This change adds no universal pause
between bursts in continuous pursuit.

## Build 170 - Window and crouching guards

enemyWindow (0x2cab98) and enemyAmbushCrouch (0x2c9b68) now have
separate native attack cycles. Window guards start upright, check for
incoming fire and wait between weapon bursts. Crouching guards lower
behind cover, rise to shoot and can enter close pursuit. enemyFiredAt
checks the player's equipped right hand, elapsed trigger ticks, distance
and horizontal facing. The native sight check still determines target
availability. Timesplitters.log records requests, attempts and ducks.

Crate poses use 477 or 478 according to weapon flags. The 0.4 second
blend leads into one-shot motion with request windows at 0.7 to 2.6
or 0.5 to 1.5 seconds. Keep the guard anchored and let the skeleton
drive muzzle placement. NPC-only animation banks include crouched idle
variants in story. Both clips have 18 bones and outlast their windows.
The 424-clip superset fits the animation allocation at 4,508,208 padded
bytes. Offline checks matched timing constants and weapon assignments
for 45 crouching and nine window placements. The ordinary XBE compiled
and passed installer checks. No game ran.

The long-range grenade branch, exact post-facing limits, co-op target
switches and reactions under interrupted sight remain incomplete or
approximate. Verify cover height, the transition out of the crate pose,
barrel clearance, repeated attacks and combined memory use on hardware.

## Build 171 - Co-op sight checks and story sentry fire

Previously, losing sight of a living player left a fixed guard locked
on that player. checkCoopTarget (0x2cda28) allows a switch to the other
active seat after a failed sight check. enemySnipe1, enemyWindow and
enemyAmbushCrouch use this rule. Rotate through tracked characters,
reserving one update in four as in aiTickBefore. Reuse the selected
guard's sight query and do not treat the replacement as already seen.
Keep hit, warning and death selections separate. Pursuing guards no
longer use the stationary cover script.

The ordinary story sentry waits 0.5 to 2.5 seconds initially, requests
one right-hand attempt and waits 1 to 3 seconds after consumption.
enemySnipe1 sets only the fire bit at 0x2ca870. Window and crouch
roles retain their weapon bursts. The storyTarget log records co-op
checks, switches and sentry requests independently.

The ordinary XBE compiled. Compile-time cases cover both directions,
a visible target, inactive partner and missing target. Offline checks
confirmed weapons for 61 sentries, 45 crouching guards and nine window
guards. No game ran. The native room collision ray and actor order
approximate the original character sight test and scheduling. Verify
occlusion, intervening characters, simultaneous cover changes, shot
spacing and both player deaths. Last Stand uses separate spawn and
objective rules and was outside this story change.

## Build 172 - Crouching guard grenade attack

enemyAmbushCrouch requests clip 459 when the target is over ten units
away, the post permits grenades and the random draw is below 0.2.
Blend over 0.25 seconds, play at 1.6 times authored speed and consume
one release after clip time 3.2. Return to cover for three to six
seconds after the clip. The ordinary gun cannot fire during the throw.

npcThrowGrenade (0x290500) uses the posed hand, facing and distance
to the target's feet. The native flight uses kind 13, the grenade1
mesh, grey light and smoke, rebound sounds and a three-second fuse.
bulletTick shares the timed bounce with kind 10 but selects explosion
style zero for kind 13. Load the model, throw clip and audio with
crouch encounters. Timesplitters.log records starts, releases and
offscreen suppression. No selectable weapon uses the NPC grenade.

Offline checks found 33 eligible placements out of 45 crouching posts.
Verified the release constants, projectile mesh, smoke color and the
18-bone clip duration (4.017 seconds). The padded 425-clip superset
uses 4,541,728 bytes of the 6 MiB motion budget. The ordinary Xbox
build and installer checks passed. No gameplay ran.

Check the hand socket, clearance, arc, audio, damage and simultaneous
throws in play. The previous camera mask approximates the visibility
gate. enemyDeleteNPC sets flag 0x80 and enemyFromSleepToAwake clears
it. Native inactive actors cannot throw, but exact sleep transitions
and offscreen suppression still need verification.

## Build 173 - Story guard sleep and wake

Separate dormant posts from awake guards evaluating sight, noise and
proximity. The previous implementation started sensing immediately.
Use the authored activation flag for placements and waves. Sleepers
remain drawable so any player camera can wake them. aiTickBefore also
rotates a single sight test toward player one every fourth update.
Warnings can activate a dormant guard directly. A sleeping crouch
post uses the crouched idle pose before entering its attack cycle.

The overseer runs on levels 2 and 23 only. Test active time strictly
above 90 or 360 ticks respectively, outside every view with no target
sight. Preserve the post and reset the attack request on sleep. Log
sight probes, camera and ray wakes, and returns in Timesplitters.log.

The ordinary XBE compiled and passed installer checks. Compared all
358 fixed placements and 352 reinforcement records against the supplied
image. Fifteen fixed placements start awake. No game ran. Camera masks
come from the previous submission. A room collision ray to the player's
eye minus 0.2 approximates the original character query. Scripted poses
finish before sleep. Verify occlusion, ambush triggers, waking through a
second camera, warning chains and return to patrol in play.

## Build 174 - Controller loss during loading

The session polled before and after loading but only acted on a missing
controller at the first gameplay poll. A replacement could be reported
missing for just one loading poll and then take over a signed-in seat.
The session now remembers missing assigned ports across both polls.
It clears those samples on the first frame so the existing pause and
reconnect path runs before movement or firing. The physical reset chord
still takes precedence. The loadPads log uses physical port bits.

The Xbox build checks every nonempty assignment mask against every
disconnect mask followed by full reconnection. Verify on hardware with
a pad swapped during loading, including a non-first port, a held trigger,
release and explicit Start to resume. A disconnect invisible to all
controller polls cannot be detected by this check.

## Build 175 - Paired trigger timing

gunTick calls gunUpdate for the right hand at 0x2948b0 and the left at
0x2948c4. Each increments its own cooldown at 0x29239c before comparing
the opposite timer at 0x292fb8. The port previously advanced both ages
before deciding. A right shot could borrow one tick from the left hand.

The right hand now sees the previous left age. The left hand gets its
own chance with both ages advanced when the right has not fired. Both
use the primary half interval even for secondary fire and dry attempts.
The recoil log counts eligible attempts per hand and right-hand waits
at the half-interval boundary. These counts include dry attempts.

Compile-time checks cover alternating bursts for intervals 2 through
40, ties, reloads and empty magazines. Offline inspection of all eight
paired sets confirmed the primary intervals and one-round costs.
Check visible kick, muzzle duration and audio against alternating shots
in play. The reported persistent flash remains unconfirmed.

## Build 176 - First-person draw order and muzzle evidence

gunGfx submits the foreground's solid work before its transparent pass
at 0x294a84. The Xbox path interleaved translucent flashes with the next
hand's solid geometry. Both hands now share one gun camera per viewport.
Their solid parts and shells precede the translucent bursts, including
during a staggered exchange. Each burst keeps its own pose until the
end of that viewport only. Choice 27 keeps its opaque part and uses the
same shot gate. The installer rejects stray translucent root geometry.

The manual build optionally reads an empty capture.flash file beside
the executable at match entry. It has no effect on input or navigation.
The first visible flash supplies the projected socket and seat. The next
advancing frame without a flash for that seat supplies the second crop.
Both use the same 192 by 144 rectangle in RGB565. After the framebuffers
retire and gameplay ends, flash.565 contains both crops in order. Check
the current Timesplitters.log for frame IDs, ticks, seat and origin before
using that file. An incomplete capture does not replace an earlier file.
The scripted build also uses this crop logic during measurement.

The ordinary build and offline catalog checks passed for 24 translucent
choices, one opaque and seven without a flash. Crop bounds were checked
for all player layouts at 480p and 720p. Inspect both crops, moving aim,
both hands, pause and weapon exchange in play. The draw order change
alone cannot establish the cause of a persistent muzzle image.

## Build 177 - Sign-on and character selection lifetime

signon_pageTick clears the Story, Arcade and Challenge selectors after
combining the signed-in records at 0x23fc44 through 0x23fc50. The old
Xbox path retained the prior group's choices whenever still unlocked.
A new sign-on now resets all three and starts Story on Easy. It checks
saved characters against the group's unlocks and uses character zero
when unavailable, following 0x23fc74. The signOnChoices log records
the new indices and the seats whose saved characters were unavailable.

storychr_pageTick writes the mission fallback at 0x23bb30. Both
fxSelectCharLeft and fxSelectCharRight change the live sign-on before
confirmation. The Xbox carousel now remembers each seat's selection
through Back and re-entry. Disk preference writes still require match
confirmation. Challenge keeps its assigned cast separate. Returning
from results with the same group does not reset the three selectors.

The ordinary build and offline checks passed for character zero, the
first arena and all nine mission pairs. Verify independent browsing,
cancel and re-entry, changing groups after a match, profile reload and
the transition from a locked Story character back to Arcade in play.

## Build 178 - Control editor input and feedback

The shared editor accepted A as a value change, including on Fire and
Aim bindings. ingame_menutick at 0x20e3e0 uses horizontal input for
value changes. Confirm at 0x20e4ac follows a page link. setup_pageTick
also opens Custom at 0x20f63c. The native editor now reserves A for
entering Custom and accepting the draft. Y cancels the nested draft.
The 19-entry table at 0x32a308 shows three rows at a time. Keep the
selection inside that scrolling window and clear parent pause hints.

Both editors request 140 for movement or entry, 141 for a value change
and 142 on exit. Pause now preloads the two missing cues. The controlMenu
diagnostic counts requests in play. Audible playback is unverified.

Compile-time checks exercised all eighteen bindings, wrap, ignored A,
cancel, acceptance and vibration mode visibility. Offline checks covered
the navigation links and confirmation flags for all 28 rows, the original
Accept Changes label and the manual XBE. Verify actual audio and labels,
independent simultaneous edits, application to each port, persistence
after restart and control response on the console.

## Build 179 - Title motion and character stage

pagebackgroundGfx assigns mode 1 to player count and mode 2 to the
three character selection pages. frontfxLogoGfx at 0x22b018 branches
to the paired pulses only in mode 1. The Xbox path had them on the
smaller setup logo. Restore the title's two alpha pulses before its
additive glow, the stronger title lettering and the quieter setup logo.
Use integer layer edges and the original last-texel endpoints. Keep the
character stage free of wallpaper and logo draws when previews load.

The opening width now sums frontfxTick's discrete increments from tick
18. The cold title settles at scale 1.525. Returning to player count
uses the separate 1.5 scale. The opening log includes the first submitted
expansion tick. The manual build passed. Offline checks compared the
scale formula against 198 updates with the supplied timing constants,
the title effect branch and the three stage page addresses.

Check the actual picture, blend intensity, flare timing, alignment,
music sync, return from sign-on and stage coverage at both resolutions.
No emulator or hardware run. The pulse phase uses the menu clock.

## Build 180 - Ending a match from pause

confirmendgame_pageTick sets 0x20000000 and calls gameLevelCompleted
at 0x20fb30. The exclusion tested at 0x21cd34 is 0x2000. The original
still calculates statistics, merges lifetime records and opens results.
Previously the native pause exit left the objective in Playing, skipping
that entire path. A confirmed exit now freezes players and records the
current level tick with a distinct non-winning outcome. Existing results,
retry and per-seat save prompts handle the rest. No mission best time,
challenge win or unlock is granted for this exit.

The manual Xbox build passed compile-time retry checks and offline checks
against the original calls and masks. Check Cancel, confirmed exit, held A,
retry, multiplayer readiness, individual save decisions and reloaded stats
on hardware. Check the results pictures and sound for each mode.

## Build 181 - Favourite level in View Statistics

statistics_pageDrawInfo at 0x23d2b4 scans 30 slots in level number order.
It combines Story and Arcade counts for Overall, keeps the first maximum
and excludes Challenge. gameStatusUpdated increments per-seat counts at
0x21cd90 and 0x21d018. Store these in the same result snapshot as combat
statistics so accepting another seat cannot save a declined round. Custom
maps use number 100 and do not index this table.

TSNE adds 240 bytes per profile. TSND and older records have no visit
history, so counting begins with the first new round. The manual XBE
compiled with category and tie checks. Offline checks compared the original
loop and modeled the previous bank prefix, all 960 counters and checksum
coverage. Verify mixed save decisions, deletion, reload, level names and
split-screen fit in the actual statistics menu. Older builds cannot read
the new bank format.

## Build 182 - Front-end disconnects and picture checks

List each missing player with the assigned physical port. A disconnect
used to allow a simultaneous Start or cancel to reset the whole sign-on.
Submit the same missing-seat notice before accepting a new exit edge.
The owner can press Y to return, or another pad can press Start if the
owner is absent. Outstanding saves keep their separate skip and retry rules.

An optional empty capture.menu beside the manual XBE at boot requests one
RGB565 image per visited menu screen. Check the menuCapture lines in
Timesplitters.log for successful writes, frame numbers and dimensions
before inspecting menu-<screen>.565. Unvisited screens can have old files.
No automatic input, profile or match selection is involved. Synchronous
image writes can affect menu timing and sound. Omit the marker for timing
and audio checks. Images may include sign-on names and stay private.

The manual build passed compile-time exit checks. Offline checks modeled
872 missing-seat layouts and found the capture markers in the XBE.
Check real port assignments, reconnect behavior, boot, title, sign-on,
setup, deliberate start and in-game reset on hardware. A captured image
cannot establish physical input, audio or external video output.

## Build 183 - First-person moving parts on the firing tick

gunUpdate calls gunUpdateParts at 0x292f1c before gunPlayerFire at
0x2931f4. The part matrix takes slide travel at 0x291860. An ordinary
shot writes the next slide displacement at 0x28e704. The native draw
previously picked up that write immediately while the weapon body still
used its earlier pose. Each hand now retains the slide, spindle and levers
after mechanism advancement and before ordinary trigger acceptance.
The depth clear uses the same sampled travel. Delayed discharge still
precedes mechanism advancement. Muzzle and drum visibility remain live.

The manual build compiled with checks for independent hands, recovery
and reset. Offline checks compared both triggers for all 14 sliding
choices in each of 31 installed catalogs. The recoil log counts drawn
hands whose sampled slide differs from the current action state.
Verify the actual barrel, slide and flash together during first shots,
held fire, dry clicks, weapon changes and paired shots at both resolutions.
A skipped simulation tick can still have no corresponding displayed frame.

## Build 184 - Match result audio

gameEndLevelSound at 0x21d098 selects by mode, level and completion flag.
The previous results path always used the pause click or stayed silent
after End Game. Story, Challenge, Escort and Last Stand now use the level
table at 0x3a0810. Its 19 pairs select a success or failure cue. The
other entries and ordinary Arcade modes use immediate cue 222.

The result page pauses the world, releases the music stream for a paired
cue, and loads only that sample into a spare character preview voice.
The maximum PCM payload is 182,896 bytes. Menu navigation uses a separate
voice. The five-tick delay from soundDelayStartEx runs on display refreshes
while simulation is paused. The resultSound entry reports actual elapsed
refreshes and whether DirectSound accepted playback. A slow load can make
the first eligible refresh later than five ticks.

The ordinary build and installer checks passed. Compared the original
26 table entries, delay, fallback and 39 sound bank records offline.
Check actual output, mix levels, mute, pause exit, restart, menu clicks,
music return and memory use on the 64 MiB Xbox.

## Build 185 - Rotating arrival effects

Builds 125 through 127 supplied the missing gradients and particle groups.
The meshes still expanded at a fixed orientation. ringspawnPropTick and
blastspawnPropTick advance yaw by 6 and 10 degrees per tick respectively.
rotatespawnPropTick advances pitch and yaw by 8 degrees. specialfxCreate
sets both angles to the same quarter turn for each of the four pieces.
The native draw now computes one scaled pose per piece for all cameras.
Delayed props accumulate rotation from creation while their scale clock
starts at reveal. The spawn log separates shell, blast and ring counts.

Compiled the manual Xbox build and compared the original rates, offsets
and delays offline. Modeled 849 visible poses including the delayed shell
and tested the rotation axes for orthogonality. Verify initial phase,
orientation, translucent overlap, room clipping and split-screen frame
times in play. Model 295 has no mesh and its visible role remains open.

## Build 186 - Ordinary match timing and capture lifetime

Segment reports can include the first paused frame. The new matchDisplay
entry in Timesplitters.log pairs consecutive distinct scanouts from active
play only. A personal menu with ongoing simulation counts. Global pause,
controller loss, results and transitions break the interval chain. Report
the resolution, player count, game mode, level, submitted and displayed
counts, uninterrupted runs, average FPS, frame times and floor violations.
Player, demo and benchmark entries are labeled separately. A clean record
requires submitted equal to distinct, intervals equal to distinct minus
runs, and no lost, skipped or untagged samples. An incomplete session or a
missing end entry cannot establish performance. Existing segment reports
remain available for diagnosis. Each segment restarts its deferred count.

Previously the segment reset also canceled capture.flash when pausing.
Keep the request through pause and resume and drain pending target reads
after gameplay if the final two crops have not yet retired naturally.

The manual Xbox build compiled. Offline arithmetic reproduced eight prior
scanout reports from hardware012, including all 103 over-budget intervals
among 14,293 intervals. A model exercised 4,094 play and pause sequences
with two queued frames. These are historical and synthetic comparisons.
Verify actual match tags, pause boundaries, image contents and both display
modes on the stock console. No new performance result is claimed.

## Build 187 - Last Stand sentry posts

enemyTick dispatches state 0x100000 to enemySnipe1 via the call to 0x2ca6a8. The converted site flag was validated and ignored.
Use the shared native sentry timer for those placements. Turn toward the
assigned player or defense directly and hold the spawn point. Preserve the
wave target and alternate cast. A pending shot waits for a right-hand
attempt before rearming. Timesplitters.log records standSentries counts.

The manual Xbox build compiled and offline checks found 19 sentry sites on
level 5, four each on 9 and 12 and none on 8 among 110 total sites. Confirm
sight lines, fire cadence, target changes after base destruction and phase
completion in play. Exact retarget timing and accuracy remain unverified.

## Build 188 - Level selection with Start

The front-end Arcade, Story and Challenge handlers read a new press at
0x23b390, 0x23c1c0 and 0x23c958. All three mask it with 0x840. Use either
A or Start for that selection. Keep Back and navigation ahead of acceptance
and leave the sign-on and game type buttons unchanged. Arcade continues to
options and Story and Challenge continue to character selection. The button
edge does not carry into the next page. Timesplitters.log records setupChoice
with the physical port, mode, level and confirmation buttons.

The manual Xbox build compiled. The three masks matched the supplied image.
Compile-time checks exercised a fresh edge, a held button, cancellation and
directions. Verify locked difficulty rejection, returning from results and
a separate intentional launch with an actual controller.

## Build 189 - Recorded controls at the idle title

This supersedes the axis interpretation and default profile in build 66.
controllerTick at 0x203470 and replayTick at 0x202eb8 establish the sample
order as left X, right X, left Y, right Y. XDM1 already stores both vertical
values followed by both horizontal values. Read that order and invert the
two vertical samples at the same boundary used for live pad input. The
previous offline comparison assumed the same wrong labels as the converter.

playerRestart at 0x27f91c forces configuration 2 and clears the motor
enable and hit flags. Use the same normal axes as Preset B with independent
default sight axes. Physical profiles and the measurement path are unchanged.
The demoInput entry identifies the level, duration and both vertical pairs.

The manual Xbox build compiled. A compile-time sample checks all four axes
and press and release edges. Rebuilding all seven files produced identical
bytes to the installed versions. All 25,288 expanded ticks matched the
supplied records. No reinstall of recording data is required. Route drift,
aim, timing, sound, dismissal and return to the title still need observation.

## Build 190 - Reconnect display and ordinary menu evidence

On acknowledgement after controller loss, reconnect can resume a live
match before the HUD prepares the zero-tick frame. The previous HUD showed
all the old reconnect panels again. Use the session pause state so only
personal menus and eliminated seats remain visible on that frame. Preserve
full coverage for global pause, controller loss and results.

The existing capture.menu marker now also saves the first submitted pause,
padlost, controls, preferences, setup, endgame, scores, briefing, results,
ready and retry screens when reached during global pause or results. Each
uses menu-<screen>.565 with the dimensions and frame ID in Timesplitters.log.
Only the pause owner's selected tab names a pause capture. Live personal
menus do not trigger disk reads or writes for this feature. An enabled
capture drains the renderer and writes synchronously while play is stopped.

The ordinary Xbox build compiled. Compile-time checks covered all 30 seat
masks across one to four players in four pause and outcome combinations.
The fixed capture IDs and filenames passed offline checks. Images, physical
reconnection, sound continuity and the return to gameplay remain unverified.

## Build 191 - Match the firing hand in the flash comparison

The second capture previously accepted any advancing frame without a
flash for the seat. A hidden gun, a dead player or a different weapon
could therefore pass as a clearing flash. Project the same hand's muzzle
socket from the actual foreground pose on each advancing draw until the
pair is complete. Restart the request if the hand or weapon disappears,
changes choice or leaves the crop. Wait if either hand is still flashing.
Keep both 192 by 144 crops in the existing flash.565 format.

The gunPose entries in Timesplitters.log identify the frame, tick, seat,
hand, weapon, projected socket, kick, pitch and slide for each retained
sample. They describe submitted geometry. Inspect both images before
judging the visible flash. Two crops cannot establish the entire recoil
curve. No change to shot timing, sound or weapon movement in this build.

The manual Xbox build compiled. Compiler checks cover mismatched hands,
missing weapons, changed choices and crop edges. Offline checks exercised
all 2,048 hand and flash mask combinations. Actual output remains unverified.

## Build 192 - Individual Story records and cheat exclusions

The original gameStatusUpdated skips lifetime and progression writes for active
cheats (0x21cd20) after calculating round awards. The native results path now
does the same, preserving any pending saves from earlier rounds.

On a successful Story delivery both players retain participation credit. Each
survivor earns a separate record flag for a first, equal or faster time
(0x21ce18 through 0x21ce80, drawStoryCompleted at 0x2111ec and 0x211360).
Collect both elimination flags before resolving a delivery on the same tick.
Results log both masks. Compile-time checks cover 64 combinations of prior
times and eliminations. The manual XBE built and offline checks passed.
Co-op result screens and save persistence still need play verification.

## Build 193 - Challenge eligibility across signed-in profiles

challengeTick stores the unadjusted team score (0x21fa50 through 0x21fb2c).
Heist can therefore have a successful score of zero. The personal score page
still displays that win. challengeAvail (0x2250a4 and 0x2250f8) and unlockedEx
(0x225498) test the combined score at 0x57c, so zero contributes no unlock
credit even when the count at 0x578 is positive.

Load all 27 comparison rules at boot. Use the first winning profile's score,
then select the minimum, first or maximum according to statsCombine at
0x21fe98 through 0x21ff30. Keep individual saves unchanged. Timesplitters.log
reports both the win and qualifying masks. The manual XBE compiled with
125 comparison cases. Offline checks covered the converted records and the
original branch table and eligibility reads. Mixed-profile unlock screens
and persistence remain unverified in play.

## Build 194 - Keep live handicap and team choices through Back

The selector used to reload both preferences from disk-backed profiles on
each entry. chrplayer_pageTick writes handicap while stepping (0x237984)
and initializes team browsing from the live preference (0x237a00). It
writes the selected team on confirmation (0x237c08 through 0x237c38).

Initialize these choices per seat at sign-on. Remember handicap steps and
confirmed team choices through cancellation and re-entry. A forced match
team leaves the preference intact. The launch path still owns the disk
write. The selection log distinguishes preferred and assigned teams.

The manual XBE compiled with checks for all seven handicaps and four team
preferences, including cancelled edits and forced assignments. Offline
checks matched the original input mask and profile accesses. Re-entry,
profile changes and saved preferences still need controller verification.

## Build 195 - Restore the full sideways and vertical recoil range

playerFireShots subtracts one half from each X and Y sample and adds the
result to itself before applying the fire mode's drift coefficient
(0x28e758 through 0x28e80c). The native path previously omitted the
doubling on both axes. Keep Z at 0.7 times the uncentered sample, preserve
the three random draws in order and retain the existing recovery timing.
18 of 64 installed trigger entries have nonzero drift.

Compile-time checks cover the center and both signs, the first recovery
step and clearing prior movement. Offline checks covered both original
arithmetic sequences, constants, coefficients and the built manual XBE.
The recoil log now reports peak absolute X and Y displacement for each
drawn hand in millionths of a view-space unit. Visible movement, pulse
duration and firing sound still require playback on the console.

## Build 196 - Separate visibility and targeting heights

playerAutoAimTick checks visibility 0.15 world units below the posed head
(0x280a00). The previous shared target point put that test 0.05 units too
low. Keep the 0.20 offset for playerTick ranking and the chosen point
(0x281b4c and 0x281cb4) and ordinary posed NPC fire (0x28f6b4). Use the
shooter's unshifted head for ranking. This keeps the same rotating query
budget. The autoAim log counts candidates compared again and those whose
updated alignment no longer beats the current threshold.

The manual XBE compiled. Offline checks read the four original offsets
and the compiler checked the relative heights around a cover edge.
Check real cover geometry, tracking while crouched, stick response,
inversion, zoom and weapon switching on the console.

## Build 197 - Challenge briefings and result messages

The original selector uses a single briefing with arrows. Match the title,
description and command rows from 0x354e38 through 0x354e98. Place the
record 60 rows below the briefing start as in challenge_pageDraw. Preserve
the Xbox button labels and leave room for the post-match notice.

challenge_pageGfx uses strings 461 through 465. Remove the added Target
row, which exposed internal comparison values including zero health for
escort challenges. A new record shows New Best Score! and the score once.
Otherwise show the current score or failure reason and Best Score with
the saved value or --. The full-width result panel preserves four titles
that the previous 25-character limit cut short. The challenge log records
the new-best flag alongside the score and personal record.

The ordinary XBE compiled. Offline checks compared the original labels,
page positions, all 27 title widths and briefing line heights. Verify
rendered spacing, selector animation, sounds, records and retry behavior
in play. The native panel and Xbox prompts still need visual comparison.

## Build 198 - Melee sound placement and swipe contacts

gunUpdate at 0x292ed0 and attack at 0x2c31e4 supply the attacking
character's position for swings. Route both through spatial playback.
Player swings use the normalized random draw above one half for 171 and
172 otherwise. Zombie swings retain the low-bit selection. The soundEvents
log counts successfully started positional swings and the subset panned
for a single listener. Split screen retains its shared centered mix.

attack calls propSwipeTest at 0x2c306c. Preserve the actual intersection
from the native swept triangle for zombie damage and impact sound. Check
cover to that point instead of the victim's torso. This follows the native
player punch collision path. The exact original collision behavior around
cover and the one-hit limit per zombie swing still need comparison.

The ordinary XBE compiled with an interior swipe hit and a miss checked at
compile time. Offline checks matched both sound origins and cue choices,
and found no secondary delayed sample in any installed trigger record.
Verify positional audio, contact sounds, sustained firing, pause and
resume, and attack timing in play.

## Build 199 - Pause and playback clocks

This supersedes the early pause description above. timeTickStart clears
the simulation delta at 0x2b67a4. lvTickAfter still calls soundTick and
musicTick at 0x226570 and 0x226578. The sound delay at 0x204f2c uses the
unpaused delta. Keep active samples, ambient loops and music running on
the Xbox audio clock. Block new gameplay events while paused. Retire
completed voices normally so resuming cannot replay a suspended gunshot.
Preserve the result distinction in gameEndLevelSound. A special result
cue silences the music while the ordinary 222 branch leaves it alone.

The audio log reports cumulative pausedRetired and pausedPackets, including
results and controller interruptions. Check actual music continuity,
dialogue tails, ambient loops, result cues and resume on hardware.
pageIn, pageOut and frontPageSet change page state and issue navigation
cues without establishing a generic transition delay. No delay was added.

The linker crashed writing the new image with default file alignment.
Align the intermediate image to 4096 bytes. The manual XBE rebuilt and
passed offline checks. All seven packaged program sections matched the
linked bytes and the three dashboard assets matched their stored digests.
No launch or timing measurement.

## Build 200 - TimeSplitter attack animation and innate weapon

chrNew assigns class 2 to characters 69 through 72 in Story or with
flag 0x400. chrRespawn at 0x288218 branches to 0x2883fc and assigns
weapon record 26. chrClearGuns leaves it intact. None of the ordinary
inventory choices maps to that record. Of 112 converted Story wave rows
for this class, 80 specify no inventory choice. Those enemies could not
shoot. The other 32 used an ordinary weapon in the native firing path.

Use the dedicated kind 6 pulse, normal cue 173 or Gun Sounds cue 236
and preload the impact effects for this class. enemyGunUpdate exits for
class 2. setTimeSplitterAnimation selects shoot_b0 (555) at double speed
with a quarter-second blend and calls gunChrFire on every update strictly
between 1.25 and 1.325 clip seconds. Sample the posed right hand for the
origin and keep the class-specific unit velocity and jitter. The npcFire
log counts started casts and release requests separately from emitted shots.

The manual XBE compiled. Offline checks compared the firing window,
weapon parameters, sample bank and wave records. The 18-bone clip lasts
2.4 seconds and adds 23,360 bytes to affected matches. The conservative
combined set of 426 clips occupies 4,565,088 aligned bytes within 6 MiB.
No hardware launch. Target acquisition and rearming still use native AI
decisions. Compare movement, casts, hand effects, sound, hits, interruption
and pursuit against the original in play. The other special attack and
locomotion clips remain outside this change.

## Build 201 - TimeSplitter pursuit and attack transitions

attack calls enemyTimeSplitterAttack at 0x2c1c34. Follow the five states
at 0x3a9e20 for the approach and rearm. Select the low run or bound after
lowering. Crossing inside nine metres commits a running attacker to
finishing its stride, rising and screaming before release. An enemy
already close while lowering can enter the firing pose directly. Only
the requested layer can finish that action during an interrupted blend.
The shot window still belongs to shoot_b0. Avoid testing aim and cover
on every tick outside that window. The voice request at 0x2c3b38 uses
cue 170 after 65 ticks. The splitterMotion log counts both approaches,
rises and voice requests. It does not prove audible playback.

Initial spawn, reinforcements and respawn select the shared standing
pose for class 2 NPCs. Keep player costumes on the player movement bank.
Use the shared animation clock for the nine selected clips, including
standing, walking and running. Reserve their data only for affected casts.

The ordinary XBE compiled. Compile-time checks covered the two strides,
the close shortcut, a retreating target and target loss during the scream.
Offline checks matched the jump table, distance and voice constants,
sample presence, clip timelines and positive forward root travel. The
combined list of 434 clips occupies 4,661,760 aligned bytes under 6 MiB.
Actual memory headroom, root travel, visibility, sound and repeated
casts need live verification. Navigation and target selection still use
the native AI. Idle variations, turn clips and hand effects need further
comparison. No game was launched.

## Build 202 - Idle, turns and scream effects

setTimeSplitterAnimation compares an idle draw with 0.6 and 0.8 to
choose standing, the long scream or the short scream. Both vocal clips
request cue 170 after 65 ticks. Use clips 560 and 561 for stationary
turns beyond 45 degrees. An idle scream no longer implies a firing
request. The native destination and yaw logic still determine when
the actor turns. Check turn direction and interruption against gameplay.

chrPropTickAfter at 0x26ea44 checks clip 553. A single random bit selects
group 10 or 11. Restore the blue or amber ambient override from 1.3 to
3.5 clip seconds. Group 10 joins the posed hands with an electric ribbon
and expands a flare above each hand. Group 11 uses six rotating tapered
arcs and three ground bursts. Use the original tselec and tsblast assets.
Build the geometry once, then use the actor's current visibility mask and
shared vertex packets for split screen. The splitterMotion counters record
requests and frame preparation. They cannot establish visibility.

The ordinary XBE compiled. Offline checks matched the original effect
constants, texture dimensions, turn thresholds and three additional clips.
The combined 437-clip list fits in 4,689,024 aligned bytes. No launch.
The separate type 20 particle streams remain missing. Confirm the ambient
override, UV orientation, winding, clipping, animation timing, sound delay,
camera masks and memory headroom on hardware. Exact visibility-dependent
random consumption and delayed audio during pause remain unverified.

## Build 203 - TimeSplitter hand particles

The two long scream variants use different streams. The original calls
at 0x2ad5d0 and 0x2ad838 request 20 group 21 or 40 group 20 particles
per second per hand. Read the style records at 0x36a148 and 0x36a0e0
for size, expansion, tint, velocity, gravity and fade. Emit on simulation
ticks at the posed hands plus 0.25 vertical units. Share the existing
bounded trail pool and additive sprite packets across all cameras.
The splitterMotion log counts particles emitted and per-view submissions.

The ordinary Xbox build compiled. The original texture check was off
by one record, corrected in build 281. The schedule produces 40/20/10
hand or 20/10/5 radius samples per hand for one, two
or three to four views over 60 ticks. No launch. Verify the hand offsets,
first and last emission ticks, brightness, random sequence and pool
pressure during simultaneous attacks in play.

## Build 204 - Cancel idle playback during loading

The idle path previously checked physical input on the title and after
loading. Both controller polls inside Session::start could see a button
and then forget it before the first playback frame. Use the title idle
threshold on all four ports at the handoff and remember activity across
both loading polls. Return to the title before a recorded tick is applied.
Dashboard requests retain precedence. Only recording playback consumes
the cancellation mask. Normal play retains its menu hold and missing
seat handling. Log pre-load cancellation or the observed loading ports.

Xbox compile checks cover all 256 pairs of port masks, including detached
buttons and both sticks. A fresh local installation from the verified
image passed the installer checks. All 74 level files, geometry and roster
matched the current offline references. The previous install folder was
preserved and is incompatible. Deploy the matching executable and data.
The timing of a real press, return to the title and audio still need
hardware checks. A press entirely between polls can still be missed.

## Build 205 - Preserve match pictures through pause and reset

An orderly controller reset bypassed the results call that saved a
completed flash pair. End the outstanding capture after the match drains.
Normal completion disarms the request first. An incomplete pair still
logs its sample count. Only trust flash.565 with a matching successful
log entry from this session. An abrupt crash can still lose both crops.

With capture.menu present, the first eligible global Start pause for
each player count saves game-1p.565 through game-4p.565. Read the last
submitted gameplay frame after the simulation stops and before the pause
overlay draws. Exclude demos, benchmarks, loading, previous panels and
nonadvancing frames. Match the gameCapture entry to the file by player
count and check saved=1, size, mode, level, tick and frame. A failed save
can retry at another pause. This uses the existing display target without
a second full-screen allocation. The synchronous write can delay pause
presentation. The ordinary match timing excludes the pause interval.

The manual build compiled. Offline checks covered capture ordering,
diagnostics and the staged installer data. All 109 data files matched
the fresh build 204 conversion. No launch. Inspect actual frames, both
muzzle crops, dashboard return, sound and input on the console.

## Build 205 - Ordinary 480-line boot in XEMU

The 64 MiB emulator loaded the manual XBE from an image containing the
110 staged files. No controller was assigned and no input was sent.
The startup log reported 640 by 480, 16-bit color, 1280-byte pitch and
60 Hz. Both storage loaders returned success. Refresh rate alone says
nothing about the number of game frames displayed.

The first scanout showed loading artwork, publisher and developer logos
and legal text. The first capture reader could not reliably read a live
target before reuse and timed out. Repeat capture held the emulator
clock during readback and matched the last scanout tag to the source
buffer before and after reading. Frame 53 showed the expanding logo and
flare. Frame 236 showed the settled logo, Connect Controller and four
disabled counts from 1up to 4up. The repeat session exited cleanly.
These images show the no-controller branch only. They cannot establish
continuous animation quality, original pixel accuracy or timing.

No audio device was exposed to the monitor for recording. Sound, attached
controllers, sign-on, match entry, gameplay, saves, reset and both output
modes on the physical Xbox still need independent verification.

## Build 206 - Restore scrolling menu textures

The build 205 game type capture had 257,722 of 307,200 pixels at
RGB565 value 0x1020. Both frontfxBgGfx grids supplied U and V but left
the projective divisor at zero. The overlay uses the room shader, which
passes that component to the sampler. Set it to one for both layers.
The original tint words at 0x22bd1c and 0x22bdbc already match after
channel conversion. The corrected title, sign-on, game type, level and
options captures show textured backgrounds with changing patterns.

Private 64 MiB XEMU builds supplied button and stick samples inside
Controllers::poll on port 3. These used the player menus and simulation
without the benchmark shortcut. The production XBE excludes that fixture.
Inspected 18 frames from build 205 and 11 from build 206 at 640 by 480.
The first session showed cancellation back to player count, name entry,
Arcade, Tomb, options, character selection, Ready, a separate launch,
the sight reticle, pause, resume and movement. The next session loaded
the same profile from a copy of the saved virtual disk and reached Tomb
again. The gun count fell from ten to nine. The native 192 by 144 crops
show a pistol flash on frame 462 and no flash on 463. The recorded
pitch changed from zero to -11.34 degrees and slide from zero to -0.05625.
This establishes one visible recoil response and flash removal only.

The capture reader stopped the emulator clock during image reads.
Do not use these runs for timing. The tests bypassed physical device
polling. No real controller, reset chord, audible mix, four-player
session, 720p output or hardware performance was established. The
ordinary executable and matching installation passed offline checks.

## Build 207 - Video startup and four-player verification

Build 206 returned from boot when 720p.flag was present but the Xbox
video settings did not enable HD. Retry the full 32-bit to 16-bit mode
sequence at 640 by 480 if either HD step fails. Keep the marker intact.
Use the selected dimensions for layout and retain the scanout checks.
Only count a 1280 by 720 scanout as HD. The matchMemory line reports
physical pages at the end of loading, not the lowest free memory in play.

Private 64 MiB XEMU tests used in-process pad samples through four-player
sign-on and setup. With HD enabled, build 206 showed four separate views
of Tomb with six bots. Build 207 loaded the same match at 640 by 480 with
HD disabled and the marker present. Inspected both sets of captures for
the four names, Ready, HUDs, aiming, controller 3 disconnect and explicit
resume, global pause and movement. In both pairs of pistol crops the
flash cleared on the next draw and the slide moved. The 640 by 480
load reported 47,164 KiB free. That scanout alone cannot confirm 480p.

A stale image path in the results fixture opened build 205. That session
was stopped and excluded. The corrected build 207 run loaded four saved
names at 1280 by 720 and reported 39,964 KiB free with ten actors. The
screens showed end-game confirmation, scores, waiting for the fourth
player, four sequential save prompts and return to Tomb selection.
Inputs accepted seats 1 and 3 and declined 2 and 4. The virtual DVD
journal was unavailable. Verify persisted statistics after another boot.

The 720p build 207 game segment logged 370 distinct frames, 369 intervals,
57.953 FPS, 17.255 ms average, 118.534 ms worst at frame 525 and three
intervals over 33.333 ms. No capture pauses occurred during active play
in this session. The 640 by 480 segment included capture pauses and
reported 149 distinct frames, 148 intervals, 55.990 FPS, 17.860 ms
average, 120.737 ms worst at frame 525 and two over 33.333 ms. Both are
emulator segment reports, not clean matchDisplay records. Check the
early spike on hardware. Physical input, reset, sound and sustained
hardware performance remain open. The production XBE excludes test input.

## Build 208 - Menu color packing

Build 206 corrected texture projection but misidentified the tint byte order.
frontfxBgGfx supplies 0x1515256f and 0x1f1f2f5f at 0x22bd1c and 0x22bdbc.
frontfxWaveyTexture extracts red from the high byte and alpha from the low
byte (0x22bbec through 0x22bc50). Convert those RGBA literals to Xbox ARGB
at the menu draw calls. The same conversion covers the reward trail
(0x240c60) and credit tint (table at 0x36d850). Loading colors retain their
previous values. Gameplay colors and texture data are unchanged.

Checked original literals, compiled the packing assertions and verified the
110-file manual package. Inspected seven 640x480 XEMU captures from an
isolated input fixture. Title, sign-on, game type, level and options now
show blue backgrounds. Character selection and ready retain natural skin
tones and blue clothing. Reward and credit screens still need visual checks.
No physical Xbox run or new performance or audio results for this change.

## Build 209 - Front-end lettering and profile persistence

frontmpgReset (0x2411b4) sets normal lettering to gray 100 over gray 20.
std_drawmenuitemtext (0x22cffc through 0x22d054) dims unavailable labels
and modulates red on selected labels. guiFlashAlpha (0x22e208) folds the
clock over 128 ticks. pagebackgroundGfx (0x230930) uses a fixed cyan
heading. textOutline (0x2023fc through 0x2024ac) offsets the edge by two
horizontal pixels and one vertical pixel. Menu glyphs use those offsets.
Colored labels share the loading text sprite path. Gameplay glyphs retain
their original constants. Disabled rows no longer darken the background
on sign-on, game type, Story difficulty and Arcade options screens.

Checked source constants, compiled and verified the 110-file manual
package. A private controller fixture booted a copy of the virtual disk
from the build 207 results session. Inspected nine 1280 x 720 captures
from player count through four sign-ons, game type, statistics, Tomb and
Deathmatch options. Selection moved from Arcade to View Statistics.
The unavailable Story and team options were dim. Statistics frames 437
and 479 showed one game and six seconds for seats 1 and 3 and zero games
and zero seconds for seats 2 and 4. This confirms the prior save and
decline choices survived a new boot on that disk. No match was launched.
Physical saves, input, audio, display timing and exact pulse phase remain
unverified. The manual package contains no fixture input.

## Build 210 - Pause transitions and displayed gameplay timing

Session::begin previously drained the renderer and wrote the entire session
report on both pause and resume. Each journal write requests a disk flush.
Retain live pause events and issue the full report once at session teardown.
The generic display report now includes panels and results. Use matchDisplay
for active gameplay. It counts consecutive tagged frames within each run.
The debugger and Timesplitters.log receive the same match summary and the
costs for the frame ending the worst interval. Ring wait overlaps drawing.
Submit-to-ready measures time through the completion interrupt, including
any earlier work still queued. It cannot isolate GPU execution time.

Verified 110 manual package files. A separate XEMU input fixture ran four
players and six bots in Tomb at 1280 x 720. Inspected nine captures from
sign-on, ready, both pauses, confirmation, scores, save and level selection.
The two pause entries at ticks 210 and 320 each advanced zero ticks. No
images were read during active play. All 308 submitted gameplay frames
displayed across two runs, yielding 306 intervals at 57.703 FPS, 17.330 ms
average, three over 33.333 ms. Worst was 124.290 ms at frame 525, tick 3.
Simulation took 5.152 ms, preparation 2.019 ms and drawing 3.532 ms.
Submit-to-ready took 409.926 ms and ready-to-scan 1.508 ms. This frame
was already queued before the previous scan. The startup delay remains
unresolved. No audio capture device was reported. Verify on hardware
before drawing conclusions about console performance or transition latency.

## Build 210 - Stock Xbox observations

The manual 640 x 480 XBE reached the original loading artwork, title and
controller prompt. No ordinary gamepad was confirmed. The external feed
showed the blue title and the native captures showed the boot, player
count and loading screens. After 5,401 idle ticks the demo opened level 14.
Its 401 displayed frames averaged 59.940 FPS with a 16.702 ms worst gap.
It ended at tick 401 of 3,612 with PlayersLost. Check that early end against
the original recording. The network drop after launch did not indicate a
startup crash. The dashboard exposed the journal after reboot.

Separate 30-second Tomb runs with four players and six bots produced
1,800 distinct frames each. At 640 x 480 the average was 59.940 FPS and
the worst interval was 16.705 ms. At 1280 x 720 the average was 59.907 FPS
and frame 113 missed one refresh (33.370 ms). That frame reused the
diagnostic capture target from frame 110. Its 15.574 ms draw time included
synchronous readback. Both capture pairs show the muzzle flash disappearing
and barrel rising on the following frame. Both logs recorded one music
starvation beginning at packet 1. These are scripted measurements.

## Build 211 - Music startup and diagnostic readback

Start the match stream after roster setup and synchronous reports, just
before regular DirectSound servicing begins. Six 32 KiB stereo packets at
44.1 kHz cover about 1.11 seconds. Previously the stream was already running
during asset loading and reporting. Load stages also advance the stall
observer, which previously reported video startup during roster loading.

Copy aligned 16-byte vectors from the write-combined capture target to a
cached row, preserving the exact pixel origin. The gun pose log now gives
readback microseconds. Checked every valid crop origin at both widths,
compiled both variants and verified the 110-file manual package.

Stock 64 MiB Xbox, four Tomb players plus six bots, 30 seconds per size.
Independently checked all 1,800 frame IDs, scan times, refresh counters and
simulation ticks per run against the summaries in Timesplitters.log.

| Scanout | FPS | Average ms | Worst ms | Missed refreshes | Over 33.333 ms |
|---|---:|---:|---:|---:|---:|
| 640 x 480 | 59.940 | 16.683 | 16.706 | 0 | 0 |
| 1280 x 720 | 59.940 | 16.683 | 16.709 | 0 | 0 |

Both runs logged zero music starvation and zero audio errors. Readbacks
took 1.143 to 1.208 ms. Inspected both four-view final frames and both
pairs of consecutive gun images. At 640 x 480 the flash cleared between
frames 35 and 36 and the barrel rose. At 1280 x 720 it cleared between
79 and 80 with the casing visible and slide displaced. These samples
do not establish all weapon timings, audible output, controller behavior
or sustained performance outside the measured sequence. The 640 x 480
log alone does not establish progressive output. The installed manual
build was read back byte for byte after removing the test executables
and markers. It remains to be exercised with a standard controller.

## Build 211 - Video mode selection audit

The hardware benchmark journal reports encoder 0x004a0104. In the linked
benchmark binary, XVideoListModes at 0xdc360 checks the adapter (4),
standard (0x100) and enabled 480p bit (0x80000). For 480 rows it rejects
entries without the high mode bit when that setting is enabled. The only
matching 640 by 480, 60 Hz entry in the table at 0x2131d4 is 0x88070701.
XVideoSetMode at 0xdcb20 passes the selected entry to XVideoInit. This
establishes software selection of 480p for the earlier measured run.
No independent signal measurement was made on the capture device.

## Build 212 - Recording checkpoints and remaining route drift

The first idle Story recording on hardware ended with PlayersLost at tick
401. Its input contains 3,612 ticks. replayReset seeds the generator with
1 and replayTick reads the low state word and draw count at 0x202ed8 and
0x202ee4. The old converter dropped both. The installer now validates each
low word by advancing the 33-bit generator to the recorded count and
stores the carry and low word at each original span boundary. XDM2 needs
all seven updated demo files alongside the new XBE. Regenerate them with
the installer. Random state correction during playback is a native
adaptation. The original checks for divergence. Live games never use it.

All 25,200 checkpoints matched. Compared 25,288 expanded ticks against
the old inputs, including held and edge transitions. Verified the 110-file
package. The ordinary XBE entered playback after the idle timeout in XEMU.
Inspected twelve screenshots. The player collected a SciFi Handgun and
Proximity Mine, took damage in the corridor and returned to the title
after 406 displayed game frames. The recording still ends early. The
debugger ring missed the final correction count. Check movement, collision,
enemy sight and damage before claiming the recording matches. The capture
reader suspended XEMU during images, so the run is unsuitable for timing.
Hardware remains on the matched build 211 manual package.

## Build 213 - Camera movement and open implementation gaps

playerRestart initializes both phases to zero, rates to 1 and 1.3 and
amplitude to 1. playerTick (0x281468 through 0x281528 and 0x282498
through 0x282724) uses three-dimensional travel since the previous tick.
Native views already consumed both offsets, but live movement never set
them. Advance once per active player and keep the base heading separate
from sight and camera sway. Log rate and amplitude in thousandths.
The Xbox build checked idle decay, running recovery and phase wrap at
compile time. Offline checks matched the original rate constants and log
fields. No launch. Verify sight alignment, respawn and recorded movement.

Known gaps, not an exhaustive comparison of all modes:

- The first idle recording still ends early in the last observed run.
  The reason for the divergence is unresolved. No change forces survival.
- Enemy firing in actions.cpp defaults to the right hand for special
  movement and unmatched poses. The paired release path lacks the
  original class-specific stop after the right shot.
- TimeSplitter navigation and target selection use native decisions.
  Matching the original choices across a recording is still open.
- Profile loading uses Xbox hard disk banks. There is no removable
  memory card selector.

Hardware still has build 211. Physical pad recognition, reset chord,
audible mix, player-driven progression and frame pacing outside the
measured Tomb scenario remain verification tasks.

## Build 214 - Enemy firing permissions and armed undead

enemyGunUpdate tests the animation's firing bits at 0x2c001c and
0x2c0310. Track the clip number across blends, direct Story entrances
and shared animation data. Replace the unmatched right-hand default
with animMake's overrides. Only the non-Story unseen pair bypasses
the pose gate. The class 1 branch at 0x2c0118 ends after a right-hand
attempt. Restore the random draw at each attempt, including visible
shots. gunChrFire selects the alternate damage record for an unseen
target at 0x28f3f8. Player trigger logic is unchanged.

Armed undead previously used an unarmed stride. setZombieAnimation
uses clip 519 at rest and chooses between 516 and 517 on travel.
Load those clips for the affected rosters. Retain each stride until
completion. Verify exact turn and blend timing, ambush transitions,
per-hand fire, burst lengths and audio against play. The npcFire log
counts special pose waits and class 1 returns. Generic enemy burst
scheduling and target selection still need comparison.

The ordinary Xbox build compiled and 110 installed files passed checks.
Compared 166 explicit special animation overrides in the supplied
executable with the native mask. 45 enable right-hand fire, none left.
The three armed clips cost 61,536 aligned bytes. The combined 440-clip
set used 4,750,560 bytes with shared data, within the 6 MiB clip budget.

The XEMU session stopped after the original title and Connect Controller
prompt were inspected with no controller attached. No gameplay, audio,
recording outcome or hardware performance was verified in this session.

## Build 214 - Stock Xbox idle recording check

The diagnostic copy used normal startup and the 90-second idle path,
captured three frames to disk during playback and returned to the
dashboard. No simulated input. At 640x480 progressive, level 14 ended
in PlayersLost at tick 410 of 3612. There were 398 random corrections
starting at tick zero. The player picked up the SciFi Handgun and
Proximity Mine. Frames near ticks 250 and 390 appeared to show enemies through
overhead geometry and pipes. See the corrected interpretation in build 216. The
player took damage, fired nine rounds and died. The recording is open.

298 distinct frames over 297 intervals averaged 24.267 ms (41.209 FPS).
All three missed refresh intervals exceeded 33.333 ms, worst 884.218 ms
at tick 95. Three synchronous capture writes interfered with simulation
and audio. There were 27 five-tick updates and a dry packet at 40.
Do not use this run to judge ordinary timing or sound. Defer saving
images until gameplay ends for future time-sensitive checks.

## Build 215 - Enemy requests and Last Stand defense targets

attack at 0x2c19bc and 0x2c19e8 samples enemyReactTime for visible
character targets even after a request. Keep a pending request through
cooldown and pose waits. Consume an ordinary request on a visible
right-hand attempt. Scripted cover and wall counts remain separate.
The full movement-dependent burst scheduling still needs work.

enemyAttackObject at 0x2c3404 through 0x2c344c compares sight time
against one second or two for class 1. Use those fixed delays for
defense objects, with a stable identity as additional attackers spawn.
The offscreen record counts reaction draws and object waiting ticks.
Native sight acquisition and resets can still differ from the original.

The Xbox build checked both timing boundaries. Offline checks matched
the two calls and thresholds in the original executable and verified
110 installed files. Read back the manual XBE and seven recordings on
the Xbox after clearing the temporary diagnostic copy and its captures.
Build 215 has not run. Physical controller and sound checks remain open.

## Build 216 - Deferred demo capture and corridor visibility

A capture.route request contains one positive little-endian uint32 tick.
During demo playback only, reuse the two flash buffers to retain the
upper center 192 by 288 pixels of the submitted frame. Copy when scanout
releases the buffer and write route.565 after gameplay. Record the eye,
orientation, field of view and up to 16 visible actors in Timesplitters.log.
No synchronous file reads or writes for this feature during simulation.

Stock 64 MiB Xbox, level 14, 640x480 progressive, diagnostic copy with
a four-second idle wait and automatic dashboard return. No pad simulation.
Tick 250, frame 495, eye (56.409,1.533,25.218), yaw 279.322, pitch -0.274,
vertical FOV 60. Compared the crop with pixel-center rays against opaque
triangles in the converted room meshes. At screen x=284, rows 40, 60
and 79 reach the upper sentry at depth 8.76. The ledge in room 33 blocks
row 80. At x=386 the pipes in room 34 block rows 233 and 263, leaving
rows 240 through 262 open at the sampled points toward the lower guard
at depth 9.76. Both edges agree with the picture. These are openings,
so the earlier report of a depth failure was incorrect for this view.
Other cameras and later frames still need independent checks.

The copy took 2272 microseconds. 404 distinct frames, 403 intervals,
59.940 FPS, average 16.683 ms, worst 16.708 ms, zero missed refreshes,
zero floor violations, no audio starvation. No audible verification.
PlayersLost at tick 404 of 3612 with 390 random corrections starting at
tick zero. Route fidelity remains unresolved even at one tick per frame.
Removed the diagnostic XBE, request and crop from the console. Installed
and read back build 216 manual as the only XBE in the game directory.
The manual XBE has not run.

## Build 217 - Story damage and enemy firing

Original chrRespawn (0x287ff8) sets health to 1. propDamage
(0x271fe8 through 0x2721f4) scales Story hits by difficulty, current
health, attacker type and squared distance before applying the region
factor and player cap. Moved the region calculation out of conventional
bullets into shared damage so melee and thrown contacts also use it.
The shared contact change needs verification outside Story.

gunChrFire (0x28fa28 and 0x28fcd4) and enemySetRoom (0x2c7f74,
0x2c80a0) inform the normalized weapon axis, offscreen chest origin
and planted firing rules. Clips 477 and 478 limit downward aim.
The stock Xbox run observed 35 muzzle and 13 chest shots but no planted
shots. Checked constants against the supplied image and verified 110
staged files.

The shortened idle wait diagnostic played the first recording on Easy
at 640x480. 44 hits totaled 5.559 before Story scaling and 1.005 before
armour after scaling (logged to thousandths). PlayersLost at tick 661
of 3612, previously 404. Both firing and damage changed. 642 random
corrections started at tick zero. The tick 600 crop shows DEMO over a
mostly dark red-tinted view. Scene correctness remains unresolved.
661 distinct frames, 660 intervals, 59.940 FPS, mean 16.683 ms, worst
16.708 ms, no missed refreshes or floor violations. No starvation or
audio errors recorded. Audible output, pad controls, reset, manual
menu-to-match flow, 720p and multiplayer remain unverified on this build.
Removed the diagnostic files and verified the installed manual XBE by
readback without launching it.

## Build 218 - Character movement at spawn

chrNew calls chrRespawn at 0x287f74. The class branches at 0x2881f8
select independent run and walk speeds and the turn limit. Normal
characters draw 8 - 2u and 4 - v, undead draw 2 + u and 1 + 0.75v.
Splitters and class 3 use fixed values. robotAI reads the turn limit at
0x2c7670 and approaches the chosen movement speed at 0x2c7760.
Apply these settings to initial characters, respawns and wave entries.
The local controller still uses player movement. Verified the four draw
sites and original constants, compiled both Xbox variants for manual
and idle playback and checked the 110 staged files.

Stock Xbox, first idle recording, Easy, 480p. The native roster at tick
zero logged 22 participants and 54 draws. The first recorded state is
draw 98 from seed 1. The missing 44 draws are unresolved. PlayersLost
at tick 675 of 3612 with 654 corrections starting at zero. The tick
480 crop shows DEMO over a close textured surface in room 78. The
capture cannot establish the correct route or character movement.

673 distinct frames over 672 intervals, 59.674 FPS, mean 16.758 ms,
worst 33.368 ms. Three intervals exceeded 33.333 ms. Worst frame 912
at tick 667 had 12.381 ms target wait and 34.188 ms submit to ready.
The frame floor failed. No starvation or audio errors logged. Physical
controls, sound, manual play, multiplayer and 720p remain unverified.
Removed the diagnostic copy and verified manual 217 remains installed.

## Build 219 - Impact smoke and explosion visibility

Build 218 submitted 4,132 impact smoke samples across views during the
first idle recording. Its worst displayed interval included a 12.381 ms
target wait. The log cannot identify which effects were visible during
that interval or establish that overdraw caused the delay.

particleNewSmoke (0x297f7c) and particleNewExplosion (0x297de0) register
spawn bounds with bgCalcRoomArray. particleTick (0x29bd7c..0x29bdd0)
queries visible rooms separately for each player. particleGroupIsVisible
uses those bits before particleGfx dispatches either group. The native
renderer previously tested camera bounds alone. It now intersects each
group with the current shared room list, combining the player masks from
all overlapping rooms. Hidden particles still age. Adjacent explosion
groups share packets only when the same players can see them. The
billboards log reports rejected particle views for each effect.

The Xbox build compiled. Checked touching bounds, vertical smoke extent,
overlapping split-screen masks, the original constants and query sites,
all 2,048 ways to partition twelve adjacent explosion groups and the
110 staged files. No hardware result for this build. Verify doorway
transitions, explosions in adjacent rooms, impact smoke, split-screen
views and displayed frame intervals at both resolutions. The three
previous floor violations and recording divergence remain unresolved.

## Build 220 - Controller impulses and Easy Story hits

propDamage at 0x2719d0 saves the incoming amount. At 0x2723bc through
0x27244c, generic and explosive hits use that amount for controller
strength even when Story scaling changed health loss. Other hit classes
use the response table at 0x365ea0. gunUpdateParts at 0x2914d4 converts
each firing hand to an integer before adding the existing strength.
joySetShock saturates at 127. Keep the native nearest-integer convention
and apply the threshold per hand before summing. The peak across catch-up
ticks still goes to the assigned pad through its saved vibration filters.
Exact rounding on the original hardware remains unverified.

After armour and health subtraction, 0x27231c through 0x272340 clears
health for class 1 on Easy Story. This includes fully absorbed contacts.
Use the original enemy identity from the post, including wave arrivals.
The nine installed initial casts contain 12 matching Easy posts, one on
level 2, nine on level 8 and two on level 23. This excludes wave spawns.
It does not explain the first recording's early death on level 14.

The damageResponse log counts changed impact strengths, Easy finishes
that would otherwise leave health, and ticks with two firing impulses.
These are simulation counters. Physical vibration, perceived recoil,
reload timing, held fire and weapon swaps still require verification.
Checked the original code and tables, compiled the manual Xbox build
with threshold, class and mode assertions and verified 110 staged files.
No hardware run or new frame timing for this build.

## Build 221 - sign-on and MapMaker text entry

stringeditTick processes motion before action (0x22f858 through 0x22f9bc).
Both keyboards now act on the new key when direction and A arrive together.
Finish trims trailing spaces. A blank result cancels (0x22fd28 through
0x22fd38), preserving any prior map field and returning an unsigned seat
to its list without writing a profile. The log records blank sign-on exits.

Use cue 141 for movement and case changes, 140 for inserted characters,
142 for deletion, rejection or cancel and 143 for Finish. Empty backspace
is silent. Retained errors do not retrigger audio on idle frames.
The Xbox menu still selects one feedback cue per tick across seats.

Checked the original key tables and cue branches, compiled all 55 key
positions with feedback assertions and checked 110 staged files. The
ordinary controller path, audible feedback and persistence across a real
restart remain unverified. No hardware run or new performance measurement.

## Build 222 - Story character initialization order

enemySetup walks the entire setup count at 0x2ba1c8 and 0x2ba2cc.
It calls chrNew at 0x2ba24c for every post before difficulty filtering.
chrRespawn rolls run and walk speeds for ordinary and undead characters.
The Xbox loader omitted those rolls for inactive posts. Preserve their
ordinals in a 16-byte mask and consume each pair at the original position,
including the tail after the last active guard. Only active characters
need bodies, meshes, animation state or gameplay slots.

Level 14 Easy has 42 ordinary posts, 21 active. The omitted 21 pairs
predict 96 draws instead of 54 at startup, still two short of the first
recorded checkpoint at 98. No padding or recording-specific overrides.
The storySetup log reports active posts, omitted actors with roll pairs
and the resulting draw count. The recording's route, early death and
later random corrections still require investigation.

Checked original call sites and compared active draw indices and final
counts against full traversal for all 27 mission and difficulty pairs.
Compiled the manual Xbox build and checked 110 staged files. No console
run, new performance measurement or proof of restored playback.

## Build 223 - Steps, landings and controller feedback

playerTick accumulates the previous floor minus the new floor at
0x282c84. The stair correction is independent of landing compression.
At 0x2836cc through 0x2837ac it loses a quarter per tick and preserves
at least 0.3 units of eye height. Carry it through playerDeathView
separately from the offset used for the inset limit at 0x280ba8.
The landing frame still uses the airborne offset decay at 0x283024.
The next grounded tick begins compression with the landing velocity.

The original landing branch at 0x2830a4 through 0x28313c sets the hit
motor above a drop of two units. Strength is (drop - 2) / 12 below ten
and jumps to one at ten. Both branches decay by 0.85. Use the existing
per-port impact path and vibration preferences. The player log counts
floor changes and generated impulses before controller filtering.

Checked original instructions and constants, compiled threshold and
step assertions and verified 110 staged files. No Xbox run. Verify stairs,
falls, crouched clearance, death transitions and physical vibration.
This does not establish a cause for the early Story recording death.

## Build 224 - Story spawning and gun dispersion

chrRespawn sets state 0x20 at 0x288054 and 0x2880ac. enemyTick
dispatches this state to spawn at 0x2bb954. The first live update
therefore rolls movement limits again at 0x2c4428 before checking
difficulty at 0x2c449c. Preserve both phases, including the filtered
posts. Fixed guards begin normal decisions on the following tick.
Wave entrants receive the creation and spawn rolls together.

The active Story branches at 0x2c4950, 0x2c49b8 and 0x2c4a20 assign
(2 - difficulty + roll) * 0.2. At 0x2c4a78 the code rejoins the common
dispersion calculation at 0x2c4b78. Apply 0.02 times this value plus
0.005 before the sentry or window quarter multiplier. This supersedes
the earlier fixed Story error. The resulting error is smaller than
before, so the change alone cannot be assumed to improve survival.

The storySpawn log separates first-update draws from setup. For the
five Easy Story recordings the fixed spawn pass predicts the following
portion of all draws between the first two recorded checkpoints.

| Level | Fixed spawn draws | Recorded total |
|---|---:|---:|
| 14 | 105 | 108 |
| 23 | 144 | 149 |
| 2 | 123 | 134 |
| 5 | 100 | 102 |
| 27 | 47 | 53 |

Checked dispatch and multipliers in the supplied code, compiled all
difficulty bounds and verified 110 staged files. The two earlier
missing startup draws on level 14 remain separate. No hardware run.
Guard behavior, wave timing, cover, route and survival remain unverified.

## Build 326 â€” Story difficulty, pickups and controls

USA SLUS_200.90 mission order at 0x32c338 starts with 23 (Tomb).
story_pageTick subtracts two from the row at 0x23c2ac. The mode 7
jump at 0x3a15e8 selects 0x228dfc. The spawn check at 0x2c449c
uses flags 64, 128 and 256. Compared the original setup records to
the staged XEN and XRW files for all nine Story levels. Post starts,
difficulty masks and wave concurrency and total fields matched.
These are authored populations. Reinforcements depend on triggers.

| Tomb | Fixed posts | Wave total | Ordinary reaction sample | Incoming scale | Health factor floor | Hit cap | Player attack scale |
|---|---:|---:|---:|---:|---:|---:|---:|
| Easy | 12 | 11 | 0.5â€“1 s | 0.4 | 0.04 | 10% | 5 |
| Normal | 35 | 28 | 0.2â€“0.4 s | 0.6 | 0.06 | 20% | 3 |
| Hard | 52 | 140 | 0.1â€“0.2 s | 0.9 | 0.08 | 40% | 1.75 |

enemyReactTime starts at 0x2c15f8. bulletTick passes projectile power
to propDamage at 0x28ac80 and 0x28af80. The region table at 0x3a7fe0
agrees with the installer channel mapping. For an ordinary enemy hit,
0x272010â€“0x2721f4 multiplies power by max(health/5, floor), the
incoming scale and a proximity factor. Inside ten units the factor
is 1 + 2 * (100 - squared distance) / (100 * incoming scale).
Apply the region multiplier (head 5, limbs 0.4, torso 1), cap the hit,
then subtract armour at 0x272260. Constants use GP 0x3b47f0.
Preserved the existing damage calculation.

In 64 MiB XEMU, in-process pad scripts selected all three rows.
Inspected each selection and checked story-start and actual loaded counts.
Seven controlled Roster::damage calls per setting used a guard and the
converted Tommy Gun primary (choice 22, weapon 19, power 0.2).
Compared health and armour deltas against an independent calculation
from the ELF. All 21 matched within 0.000001 of full health. Cases
covered 12 and 5 unit torso shots, a capped point-blank head shot,
a limb, 10% starting health and partial and full absorption. Seven
additional live Normal guard hits agreed within log rounding. No live
hits were sampled in the Easy and Hard runs. Sight, exposure, firing
cadence and time to death in free play still need comparison.

The scripted kill used direct damage and repositioned the player for
contact after the death and weapon flight. All three runs logged one
release, one pickup and zero missed drops. Inspected the gun on the
ground and the acquisition message. The first Hard check timed out
before release and the extended test passed. The hardware 325 diagnostic
forced Cyberden (14) and froze. Its cause remains unknown. The revised
allocation counts eligible weapons after item selection.

| XEMU diagnostic | Distinct frames | Intervals | FPS | Mean ms | Worst ms | Over 33.333 ms |
|---|---:|---:|---:|---:|---:|---:|
| Easy | 460 | 458 | 48.552 | 20.597 | 467.133 | 4 |
| Normal | 460 | 458 | 48.553 | 20.596 | 467.155 | 4 |
| Hard | 460 | 458 | 48.553 | 20.596 | 467.112 | 4 |

Native framebuffer reads intentionally held individual frames for
450 ms. These runs cannot establish the hardware frame floor.
Inspected the white flash and black shutter in solo and two-player
Arcade, two loading wheel phases, silver sight, aim offset, toggle,
pause settings and pickup. The wheel follows nv2a_draw_loading_frame
in Perfect-Dark-X 46aa1ed530008060a0ee6a0b90d47590b5f400ed.
The reticle uses N64Recomp menu_renderer.cpp silver #c0c0c8.
Original preserves playerTick rates. Both speed defaults are 0.75x
by choice. Tested all four steps independently in each mode and a
profile write. Verify old-save migration, physical sticks, audio,
other Story encounters and hardware stability separately.

## Build 327 â€” Release the gun on the lethal hit

The USA enemyDie tail jump at 0x2c6ff4 goes directly to chrClearGuns
(0x288928). The call at 0x288984 sends the right-hand weapon to
propDrop (0x26eee8) before clearing its pointer at 0x28898c.
enemyDeleteNPC can also clear guns, but the pointer is already gone.
Build 326 waited for leaveBody and could delay release by the entire
death clip (5.55 s observed for 576). Use the live contact pose on
the lethal hit and update the weapon bounds from the same transform
as the rendered mesh, including at tick zero and on landing.

Tested on 64 MiB XEMU with isolated snapshot storage. A generated
37,728-byte TSNE save loaded into a fresh SignOn with 0.75x, 0.75x,
crosshair on. Both TSNF writes reloaded identically in fresh instances.
After pause edits the active profile read back 0.50x, Original, off.
The landing event submitted cue 196 with no missed cues. Audible output
and real controller response remain unverified.

In Tomb an injected lethal hit after simulation at tick 243 landed
the gun at 263. Separate tests used in-process trigger input, scripted
position and aim, and repositioning onto the item for collection.
Easy and Normal started the encounter without a Tommy Gun. Pistol hits
killed the guard and produced a visible gun, pickup text and 8 and 6
additional rounds respectively. Normal later reached the player death
results screen and the emulator was closed there. Hard used the placed
Tommy Gun, then collected the guard's gun for 13 more reserve rounds.
The two pistol records in the original setup use mask 192, excluding
Hard. Shooting tests count the hit tick as the first flight tick.

| Test | Release | Landing | Distinct frames | FPS | Mean ms | Worst ms | Over 33.333 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Easy injected hit | 243 | 263 | 460 | 48.552 | 20.597 | 466.694 | 4 |
| Easy pistol | 309 | 328 | 233 | 37.878 | 26.401 | 466.801 | 5 |
| Normal pistol | 324 | 343 | unavailable | â€” | â€” | â€” | â€” |
| Hard Tommy Gun | 335 | 354 | 232 | 35.124 | 28.470 | 483.345 | 6 |

The 450 ms capture holds affect the displayed intervals. These
diagnostics do not establish production or hardware performance.

A second Hard run tracked the landing point. The floor gun was
visible, disappeared on pickup and increased reserve from 96 to 125
for a logged 29-round drop. Release tick 328, landing tick 347.
225 distinct frames, 34.761 FPS, 28.768 ms mean, 467.030 ms worst,
six intervals over 33.333 ms including capture holds.

### Build 327 controller and audio verification

In a private Xbox build in 64 MiB XEMU, passed all 256 original
signed samples through the Xbox axis quantizer and Movement::plan
at each of four speeds, in normal and manual aim, on both sticks and
with both inversion settings. All 8,192 cases agreed within 0.00001
degrees per tick and 0.000001 normalized sight position. The reference
used joyFixVal (0x203088) and playerTick (0x281800â€“0x281a18).
For lower settings the expected camera rate is the original times the
selected gain. The movable sight blends squared and fourth-power
travel so full reach remains available.

At 640x480, half travel at default aim moved the silver sight 52 pixels
right without a camera turn. Disabling the hip sight removed it from
the centre. Compared all RGB565 pixels of loading phases 0 and 3
with the eight reference squares and black background. Zero mismatches.
155 distinct frames, 39.253 FPS, mean 25.475 ms, worst 466.677 ms,
three intervals above 33.333 ms including deliberate capture holds.

In a separate Easy pistol run the APU reported playing and then
finished for both cue 196 (landing, 22,064 samples) and 133 (pickup,
7,084 samples). Both channels had positive gain. The PCM peaks were
28,672 and 28,828 respectively. No device errors. 321 distinct frames,
39.790 FPS, mean 25.132 ms, worst 466.685 ms, six intervals above
33.333 ms including capture holds. Speaker output remains unverified.

The private console diagnostic has its own filename prefix for saves,
logs and captures. It requests the dashboard on exit. The earlier
diagnostic deliberately waited for XBDM after exit. Whether it reached
that wait on the frozen console is unknown. Physical verification is
pending. The production executable contains neither diagnostic path.

### Build 327 on a 64 MiB Xbox, December 30

Recovered the build 325 journal from the console. The original QA binary
matched the local copy. Cyberden crashed on frame 709 in Roster::animate
at 0x000aa0ca reading 0x3e19999a. The failure preceded the debugger
wait. The bad pointer is consistent with the old allocation overrun,
but the log alone cannot establish the writer. Build 327 completed the
same Cyberden Easy start, SciFi Handgun pickup, firing, aim, controls
edit and dashboard return. Tomb and two-player Arcade also exited cleanly.

Inspected native 640x480 captures. Solo and player two shutters closed
without red. Player one's panel remained visible. Both wheel images
matched the independently checked XEMU frames byte for byte. Tomb drew
ten wheel frames. The silver sight moved under aim, and the hip sight
disappeared when switched off. The previous save format and two newer
generations reloaded identically in the private test bank. The Xbox
reported all four expected angular rates in both modes.

On Easy in Tomb, scripted aim and trigger input hit guard 10 on ticks
211 and 226. Choice 22 left the hand on 226 and landed on 245. The
gun was visible while animation 582 continued. Scripted movement onto
the gun removed it, added 19 rounds (reserve 30 to 49), displayed the
Tommy Gun message and switched weapons. Cues 196 and 133 played and
finished per DirectSound. No missed cues, starvation or audio errors.
Physical stick feel and speaker output require a human check.

| Diagnostic | Distinct frames | Intervals | FPS | Mean ms | Worst ms | Over 33.333 ms |
|---|---:|---:|---:|---:|---:|---:|
| Tomb | 321 | 319 | 52.243 | 19.141 | 150.150 | 14 |
| Cyberden | 260 | 258 | 56.440 | 17.718 | 83.417 | 5 |

These runs include synchronous captures and diagnostic writes. The
previous 323 manual journal shows two Tomb Easy attempts with 12 fixed
posts each, 40 and 53 incoming hits and zero manual sight views. Both
averaged 59.940 FPS with no floor violations. These older results
cannot establish performance for 327.

For pre-release testing keep only the newest default.xbe on the console.
Test saves may be overwritten. Retrieve diagnostics into the repository
and remove test executables and captures from the console after use.
The installed 327 manual executable matched the local build byte for
byte. The dashboard was left open.
