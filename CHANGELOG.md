# Changelog

## 0.6.1-dev

Both players must update. The network protocol is 1.1060 and does not connect to 0.6.0. Saved games from 0.6.0 can be carried over: copy `.local/profiles` to the new folder.

### Fixed
- **Black cubes and squares.** Cans, snacks, the coffee maker, microwave, sinks, toilets, hand dryers, dents and shot-off gear were drawn as black boxes when the game data came from an older Reprisal. The launcher and setup now check that the data is from Reprisal 2.1.0 and prepare it again if it is not. Saved games are kept.
- **Lifts.** The inner doors shook against the car during the ride, and the car paused and jumped when it reached or left full speed. Both now move smoothly.
- **Helmet in cutscenes.** The Marine's helmet slid about on his head, for example in the scene with Dr. Ishii in Mars City Underground.
- **Loading saves after a data update.** Clients were thrown out to the console when a saved item was read with the numbering of the older data.

## 0.6.0-dev

First public version: two-player Reprisal 2.1 campaign, saving anywhere in a map, station interactions, gore, weapon modules and the ballistic shield in co-op, optional Hellraiser support, and the installer.
