# Client frame (WS7)

`dc::client::Client` (`engine/client`) is the game client: 1 to 4 local
players sharing one replicated world (`net::ClientWorld`). The game always runs
an authoritative server: in process over loopback for single player and split
screen, over GameNetworkingSockets for `--host` and `--connect`.

## One frame

1. **Network.** `ServerWelcome` assigns player ids and the tick rate.
   `ServerUpdate`s go into the `ClientWorld`; server edits and chunk unloads are
   also passed to the mesh scheduler.
2. **Reconcile.** For each local player, the latest `CommandAck` resets the
   predicted state to the server's and replays the commands the server has not
   applied yet. The visible correction is smoothed out (snaps past 2 m).
3. **Look and edit.** Look input turns the camera every frame. The crosshair
   ray (5 m) picks a voxel, which the renderer highlights. A break or place
   click changes the local world at once (prediction) and rides on the next
   command. The client refuses edits the server would refuse (air, a block
   inside a player, an unloaded chunk).
4. **Commands.** At the server's tick rate (30 Hz) each player's movement
   intent becomes a `PlayerCommand`; the client steps `world::stepMovement`,
   the same code the server runs, and sends every unacknowledged command (up to
   16 per player) on the unreliable channel. The camera interpolates between
   the last two predicted states.
5. **Rollback.** A predicted edit is confirmed when the server sends that
   voxel's edit. If its command is acknowledged and the edit still has not come
   30 server ticks later, the server rejected it and the client puts the old
   block back.
6. **Meshes.** `MeshScheduler` (`engine/client/src/mesh_scheduler.*`) drains
   the world's dirty queue. Chunks touched by an edit (and neighbours sharing
   the edited border) are meshed on the main thread, so the edit is on screen
   the same frame. Other dirty chunks are meshed on job-system workers, nearest
   to a player first, up to `maxMeshJobsPerFrame`; results upload within
   `maxUploadsPerFrame`. Each scheduled mesh carries a per-chunk epoch, so a slow
   job never overwrites a newer mesh. All-air chunks need no job.
7. **Views.** One `render::View` per player, laid out by
   `render::splitScreenLayout`, at 16 chunks of view distance alone or 10 in
   split screen.

## Saving

`SimConfig::saveDir` opens a `world::RegionStore`. An existing world's metadata
sets the seed and tick. Chunks stream in from the save before falling back to
generation; chunks players edited are written by `Sim::save()` and whenever
they unload. The game saves every 60 s and on exit; the dedicated server saves
on exit.

## Tests

`tests/client_game_test.cpp` runs the real client against an in-process server
with a recording renderer: chunks stream into meshes, predicted walking agrees
with the server, break and place re-mesh in the frame of the click and reach the
server, four split-screen players each get a view and a server player, and an
edit the server rejects (another client dug the block away first, 100 ms lag)
rolls back.
