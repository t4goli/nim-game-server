# Nim Game Server

A TCP server for hosting concurrent games of Nim. The server accepts clients, pairs players, validates protocol messages, manages game state, and reports wins or forfeits.

## Build

```sh
make
```

## Run

```sh
./nimd PORT
```

To run the automated tester while the server is running:

```sh
./test_nimd PORT
```

## Project Files

- `nimd.c`: server implementation, message parsing, matchmaking, game state, and client cleanup
- `test_nimd.c`: automated tester for protocol and gameplay behavior
- `Makefile`: builds the server and tester

## Features

- TCP server for multiple simultaneous clients
- Concurrent game handling with `select()`
- Strict message header and length validation
- Player matchmaking
- Duplicate-name and invalid-name handling
- Turn enforcement
- Move validation for pile index and quantity
- Forfeit handling on invalid moves and disconnects
- Automated tests for malformed messages, edge cases, and concurrent games
