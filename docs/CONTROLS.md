# VR controls

Button names follow the A/B/X/Y layout. Hold **Y** to reveal the HUD.

## GOG 1.1 and Steam Standard (build 3684)

Start with empty hands. Reach behind either shoulder with either hand and
squeeze **Grip**. Hold it while carrying the weapon. The first gun usually
starts on the right. The ammunition readout follows the hand holding each gun.

| Control | Action |
| --- | --- |
| Hold Grip near a portable extinguisher, canister or cylinder | When the game offers pickup, hold Grip on a free hand. You can carry one object in each hand or fire a gun with the other hand. Release either Grip gently to drop that object, or swing and release to throw it. |
| Grip while touching or pointing at a loose weapon | Aim your hand at the weapon to see its icon and **Grip** prompt. Squeeze to take that copy. Direct contact also works. |
| Release Grip behind a shoulder | Stow in that holster. Each shoulder holds one weapon. |
| Release Grip away from the shoulders | Drop the weapon or throw it with a swing. |
| Strike with a free hand, a gun or a portable object | A punch, a strike or a thrown weapon can knock down a nearby enemy. |
| Grip the handle with your free hand, then release the first grip | Pass the gun between hands. |
| Grip the fore-end | Steady a long gun with your other hand. Bring it to the shoulder to engage the virtual stock. |
| Left and right triggers | Fire each held gun independently or both at once. |
| X / A | Reload the left / right weapon. Either button works with one gun. Free one hand for manual reloading. |
| Y | Interact. Hold to show ammunition. |
| Left stick click while moving | Hold to sprint. |

Release Grip during the fast part of a swing to throw a gun or portable
object farther. The throw starts where you open your hand. Follow-through
doesn't move that point. Pause briefly before releasing to drop it nearby.

In **Options > VR Settings**, choose the original crosshair, hit markers,
physical reload and red laser. For a physical reload, eject with X or A,
squeeze Grip at your belt, bring the magazine to the well and release.
Rack the action if necessary. An empty well expands the belt area.
Both shoulders are reserved for weapons.

You can carry two guns and keep two more on your shoulders. Use different
holsters to keep two copies of the same model. Stowing a matching gun on
an occupied shoulder transfers the rounds into the holstered gun's reserve
and consumes the duplicate. A sound confirms the transfer. If the models
differ, the old gun falls to the ground and the new gun takes its place.
The opposite shoulder stays unchanged.

Loose rounds are shared between compatible guns in both hands and both
holsters. With a second gun of the same model you can use that reserve
immediately, without merging the guns. Each gun keeps its own magazine
and chamber. The wrist totals include the same shared reserve, so do
not add the totals together. Throwing one copy leaves loose rounds with
the remaining compatible gun. Compatibility follows the game's pickup
table. A matching class such as SMG or shotgun alone is insufficient.

Hold **Y** to see both wrist panels. The top row shows the gun in that
hand and its total ammunition. The segments show the rounds left in its
magazine. The dim lower row shows the gun and total ammunition on that
shoulder, even after a cross draw. An empty hand hides the magazine bar
and its outline. A quiet rustle signals shoulder contact. Drawing and
stowing have distinct sounds.

Each gun keeps its own magazine, even if two guns share a model. Use X
or A to start a reload. An empty gun stays empty until you reload it.

For fine adjustments, set `AimPitchTenths` and `AimYawTenths` under
`[Hands]` in `vr.ini`. Both default to zero and accept −150 to 150 in
tenths of a degree. Positive values aim up and right respectively.
The correction applies to both hands. Restart the game after editing.

Holster vibration, reduced spread and virtual stock are on by default.
The spread adjustment affects SMGs most. A fore-end grip narrows the cone
further. Bring the butt to your shoulder and steady
the gun for an additional reduction. A quick sweep releases the damping.
Movement, turning, calibration, B, pause and F9 follow the table below.

## Movement and menus

| Control | Action |
| --- | --- |
| Left stick | Move, including inside the helicopter passenger cabin. |
| Left stick click | Switch walking / running while standing. |
| Right stick | Turn. |
| Right stick click, held 0.65 seconds | Calibrate VR height and body position. Stand naturally. |
| B, tap | Crouch / stand; press to get up when wounded. |
| B, hold near an eligible low obstacle | Vault after about 0.35 seconds, standing or crouched. |
| Menu | Pause. In menus: stick to select, A to confirm, B to go back. |
| Keyboard F9 | Toggle VR output. |

## Vaulting and peeking

Face an eligible low obstacle with the headset, approach and **hold B** to vault.
Release B before trying again. Use Y to interact. No stick movement
or cover attachment is needed. Lean physically to peek around corners or over cover.
The visible body and view adapt; original collision and damage still apply.

## Physical reloading

**Options > VR Settings > Physical reload** starts enabled on fresh
installations. You can eject a magazine with both hands occupied. Free one hand to insert its replacement.

1. Press **X** or **A** as described above.
2. Hold Grip with a **free hand** at your belt
   to take a replacement. Eject the old magazine first.
   A hand supporting the fore-end cannot also take a magazine.
3. Bring the replacement to the well / open cylinder and release once seated.
4. If needed, grip the slide / charging handle, pull back and release. A loaded
   chamber can fire after magazine removal. Racking ejects its chambered round.

After loading an empty weapon, grip its slide or charging handle, pull back
and release. Listen for the click. The location and travel vary by model.

Release an unused spare away from the well to return its rounds. Ejected
magazines fall briefly and disappear. By default their remaining rounds
return to the reserve. A chambered round stays loaded. This also covers emptied revolver rounds.

Meshes and original mechanical cues come from your installed game. Sounds are
read into memory: no game audio files are bundled or written out. Generated
mechanical cues cover unavailable sounds. Unknown mechanisms can keep stock reload.
