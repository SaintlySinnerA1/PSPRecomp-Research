# Engine notes for modding (2026-12-07)

Facts the mod platform (host/mod_*.cpp, console_lua.cpp) relies on. H = read
in the disassembly, M = inferred. Addresses are in symbols.txt too.

## Objects

* Vtable pointer at **obj+0xC0**; slot n at vt+8+4n. `GameObject_DispatchMessage`
  0x088ED3C4 maps message ids 1..8 to slots 6..13, called handler(obj, senderId, msg*). H
  * 0 deleting dtor, 1 Reset (recycled), 2 SuspendState, 3 IsInRoom, 4 post-update
    (pause states only), 5 SetCulled, 6 msg1 Setup, 7 msg2 Release, 9 msg4 damage,
    10 msg5 events, 16/17 joint transforms, 18/19 net state, 20 BuildActSeq (Creature).
  * kVtbl_Enemy 0x08A88890 (9 Enemy_OnDamage 0x089797E8, 21 SelectMoveAction),
    kVtbl_Boss 0x08A88D0C (26 Update, from Boss_StateMain 0x089C8AD0),
    kVtbl_Human 0x08A87638, kVtbl_Player 0x08A87694, kVtbl_Bullet 0x08A876F0.
* **Per-frame update is a state PTMF at obj+0x68** (12 bytes {0, -1, func}), called by
  `ObjMgr_Update` 0x088EC4CC for each live object; set with `GameObject_SetState(obj, pmf*)`
  0x088EAC40. player+0x70 is that PTMF's function word. Creatures also run an action
  update PTMF at +0x2EC. H
* Drawing is per render component (EnemyRes, HumanModel), via System_DrawProcs; not a
  vtable slot.
* No fixed object cap (heap + linked list). Recycle pool 60; 50 messages; 300 hit records.
* `ObjId_Alloc(slot)` 0x088EB298 = ((slot+1)<<24)|counter++; `ObjId_AllocLocal` 0x088EB22C.

## Messages and damage

* Message 0x68 bytes: payload +0..0x4F, id +0x54, sender +0x58, target +0x5C, delay +0x60,
  payload words +0x64 (`GameMsg_SetPayloadEnd(msg, end)` 0x088ED58C).
* `GameMsg_Alloc(mgr)` 0x088EC388 (0 when the pool of 50 is empty).
  `GameMsg_Send3(mgr, msg, id, senderId, targetId, delay, targetObj)` 0x088EC268.
* Ids: 1 setup, 2 release, 3 lift, 4 hit/damage, 5 events (to the root spawner = spawn;
  to the player type 7 = die), 6 bullet impact, 8 pickup.
* `Hit_PackPayload` 0x088EA3CC(dst, srcType, joint u8, atk s16, attr u8, mult u8, u8, word,
  f12-14 pos, f15-17 dir, f18,f19,sp+0 dir2, sp+4 attacker id, sp+8 s8 attacker player)
  returns dst+0x28. Payload: +0 source typeword, +0x16 attack, +0x19 attribute,
  +0x1A multiplier, +0x20 attacker id, +0x24 attacker player slot (-1 = none).
* `Actor_ApplyDamage` 0x088ED940: health -= max(atk-def,1)*mult/12*100/div.
* Template: `Creature_UpdateDot` 0x088844C8 -- alloc msg, fresh sender id
  (ObjId_AllocLocal: targets ignore senders in their 10-entry hit list at +0x160),
  pack, set end, Send3 id 4. Typeword 0x2D0006 (DOT) gets no flinch; a bullet typeword
  0x34kkkk does (looked up in g_bulletParamTable). Enemies drop it as friendly fire if
  +0x24 < 0 and the bullet kind is outside 0x2A..0x3A: set +0x24 = 0 to hurt enemies.

## Collision

* Hit list 0x10C bytes; ObjMgr+0x14C holds a *pointer* to the shared one
  (`lw list, 0x14C(mgr)` in Actor_RaycastLevel / Actor_IsLineOfSightClear). `HitList_Reset` 0x088D61E4,
  `HitList_Count` 0x088D61DC, `HitList_Get(list,i)` 0x088D61EC. Record: +0x10 point vec4,
  +0x20 normal vec4, +0x74 id, +0x78 typeword, +0x7C flags of the object hit.
* `ObjMgr_HitTestActors(mgr, list, p0*, p1*, mask, excludeId)` 0x088EC0B0, v0 = hit.
  mask 0x208 = level + gimmicks; | 0x40 = creatures too.
* `Level_RaycastObj(obj, list, p0*, p1*, 0)` 0x088E8C78 -- level geometry only.
* `Actor_IsLineOfSightClear(target, viewer, end*)` 0x088EEAAC.
* `Actor_RaycastLevel(actor, top*, bottom*, float *outY, recordGround)` 0x088EDF58.
* `Creature_Collide(c, c+0x1E0, c+0x1C0, 1, f12 radius)` 0x088857E0: floor + wall
  sliding + creatures. Move a creature: copy +0x1E0 to +0x1C0, add the step to +0x1E0,
  call this (as Enemy_ActMove 0x08977834 does, radius +0x308). Creature yaw +0x1F4.
* `Creature_SetAction(c, index, table)` 0x0888A53C; enemy action table +0x450.

## Heap

* `Heap_Alloc(size)` 0x0880412C (0 on failure), `Heap_AllocAligned(size, align)`
  0x0880408C; one arena at 0x08A897C0, 0xEC2420 bytes, 0x30-byte headers (+4 state,
  +8 size, +0x18 next). Frees are deferred to Heap_ProcessPendingFrees each frame.
  No locking: call only from the main guest thread between frames.

## Renderer (host/ge_gpu_backend_dx12.cpp)

* Everything (GE translation, DX12, console/Lua tick, audio submit) runs on the
  emulation thread; Dx12GeState has no mutex.
* `ge_gpu_backend_finish_color_frame` records and draws a game frame; smooth-look
  reprojection and frame interpolation re-run it with saved batches (`s.replaying`).
* Depth is cleared to 0 (GREATER = nearer) per frame and the game clears depth again
  (clear-mode batch) before its HUD: world draws must go before that batch.
* Scene camera: `dominant_scene_view`; a batch's GeGpuHardwareTransform carries
  view, view_to_clip, viewport, fog; `make_transform_constants` folds it for D3D.
* All presents go through `record_direct_present` -- the place for a 2D overlay.

## Audio (host/audio_output.cpp)

* waveOut 44.1 kHz stereo s16, 512-frame blocks polled; PSP channels resampled into an
  int32 ring under AudioState::mutex. Mix host voices in `queue_one_block` before the
  clamp loop.
