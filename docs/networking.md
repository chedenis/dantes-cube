# Sim and networking (WS8)

Every game, including single player and split screen, is a client talking to
an authoritative server. Only the server changes the world; clients send
intent (`PlayerCommand`) and draw what the server replicates.

## Pieces

| Piece | File | Job |
| --- | --- | --- |
| `Sim` | `engine/sim/src/sim.cpp` | 30 Hz fixed tick. Applies commands in sequence order (one `stepMovement` per command), validates edits (reach, support, no placing inside a player, valid block id), streams chunks in around players (64 generated per tick, nearest first) and drops chunks nobody is near. Unloaded chunks are solid to the sim, so nobody falls into ungenerated space. |
| `Server` | `engine/sim/src/server.cpp` | Sim + Transport + Replicator. Handles hello/welcome, queues commands per player (max 3 applied per tick), kicks bad clients, sends updates. Runs in the game process (loopback) or headless in `dantes_cube_server`. |
| `stepMovement` | `engine/world/src/physics.cpp` | Box-versus-voxel movement shared by server and client prediction. Deterministic, axis-by-axis sweep (Y, X, Z) that cannot tunnel at 60 m/s. |
| `Replicator` | `engine/net/src/replicator.cpp` | Per connection: which chunks it holds, which entities it knows. Sends new chunks nearest first under count and byte caps, edits only for held chunks, unloads after a 2 s grace, despawns entities leaving interest. |
| `ClientWorld` | `engine/net/src/client_world.cpp` | The client's world copy. Ignores entity/ack data older than the newest tick seen. |
| Loopback | `engine/net/src/loopback.cpp` | In-process transport with simulated latency, jitter, loss and duplication for tests. |
| GNS | `engine/net/src/gns_transport.cpp` | GameNetworkingSockets over UDP (`DC_WITH_GNS`, vcpkg feature `net`). |
| Protocol | `engine/net/src/protocol.cpp` | Little-endian binary encoding; the decoder rejects truncated, oversized or out-of-range input. |

## Per-tick traffic

Client to server, `Channel::Unreliable`: `ClientCommands` with every command
not yet acknowledged (up to the last 8), so a lost packet costs nothing.

Server to client, every tick:

* `Channel::Reliable`: a `ServerUpdate` with chunks, unloads, block edits and
  despawns, only when there are any. These share one ordered lane so a block
  edit can never arrive before the chunk it belongs to.
* `Channel::Unreliable`: a `ServerUpdate` with entity states and command acks.

`Channel::Chunks` is configured as a lower-priority GNS lane but is not used
yet: moving chunks onto it needs the client to order edits against chunk
snapshots by tick, which needs a small `ClientWorld` header change.

## Joining

1. Transport connects. 2. Client sends `ClientHello` with 1 to 4 local player
names (split screen). 3. Server adds one sim player per name and answers
`ServerWelcome` with their ids, or `Disconnect` with a reason. 4. Commands and
updates flow until either side disconnects; the server then despawns the
client's players.

## Running a server for online play

```sh
./build/linux-release/bin/dantes_cube_server --port 27020
```

Clients connect to `ip:port` (`createGnsClient("203.0.113.5:27020")`). Host
names are not resolved yet. Forward UDP 27020 on the host's router.

## Known gaps (next WS8 steps)

* Saving: edited chunks stay in memory; writing them through `RegionStore` waits on WS2.
* `cmake/vcpkg-ports/gamenetworkingsockets` overlays the vcpkg port so static Windows builds link protobuf statically; drop it when upstream fixes the port.
* Chunk snapshots are uncompressed (64 KiB for a mixed chunk); compression is WS2/WS6.
* A public client-session API (hello, commands, prediction replay) so `engine/client` does not
  re-implement `tests/net_test_client.hpp`; this needs a header PR.
* Break timing (hardness), inventories and line-of-sight checks on edits.
