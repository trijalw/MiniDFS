# MiniDFS: Mini Distributed File System Simulator

MiniDFS is a simplified, modular distributed file system simulator written in C++11, heavily inspired by the architectures of **Google File System (GFS)** and **Lustre**. It is designed to demonstrate core concepts of distributed storage, including chunk-based file splitting, replication for fault tolerance, automatic load-balancing, storage usage reporting, and node failure detection.

---

## Key Features

1. **Chunk-based Storage**: Files are split into fixed-size 1 MB chunks for balanced storage distribution.
2. **Replication Factor = 2**: Each chunk is stored on a primary storage node and replicated to a secondary node.
3. **Heartbeat Monitoring (5s)**: Storage nodes send heartbeat signals to the Metadata Server every 5 seconds to report their health and disk usage.
4. **Fault Tolerance**: If one storage node fails, the client dynamically falls back to the surviving replica node during downloads.
5. **Multi-Client Concurrency**: The Metadata Server and Storage Nodes handle concurrent requests using multi-threaded execution.
6. **Automatic Load Balancing**: The Metadata Server assigns new chunks to the active storage nodes with the fewest stored chunks.
7. **SHA-256 Verification**: Every chunk is checksummed on upload and verified on download to ensure data integrity and detect corruption.
8. **Upload Retry Mechanism**: The client retries writing a chunk up to 3 times in case of transient network issues.
9. **Interactive CLI**: Rich command-line client for uploading, downloading, checking file layout, listing files, and displaying storage status.
10. **Cross-Platform Portability**: Native POSIX socket and directory structures on Linux/WSL, with Win32 mappings allowing compilation on Windows.

---

## System Architecture

```
                  ┌──────────────────────┐
                  │  Metadata Server     │
                  │  (Ports: 9000, 9001) │
                  └──────────▲───────────┘
                             │
            Control Queries  │   Heartbeats (every 5s)
            & File Layout    │   & Capacity Updates
                             │
 ┌──────────┐             ┌──┴────────────────────────────────┐
 │  Client  ├────────────►│  Storage Nodes (Ports: 8001-8003) │
 │  CLI     │ Chunk Reads │  [node1, node2, node3]            │
 └──────────┘  & Writes   └───────────────────────────────────┘
```

- **Metadata Server (MDS)**: Maintains the namespace (file catalog, chunk mapping, active/inactive node status, and replica addresses). Metadata is persisted locally in `metadata.db`.
- **Storage Nodes (SN)**: Listen for read/write requests from clients, manage chunk binary files (`.chunk`) and metadata (`.meta`) on local disks, and report heartbeat status.
- **Client**: Connects to the MDS to resolve chunk allocations, connects to the designated Storage Nodes to perform uploads/downloads, and offers a user-friendly CLI.

---

## Directory Structure

```
MiniDFS/
├── client/                 # Client CLI sources
│   ├── client.h
│   ├── client.cpp
│   └── client_main.cpp
├── metadata_server/        # Metadata Server sources
│   ├── metadata_server.h
│   ├── metadata_server.cpp
│   └── metadata_server_main.cpp
├── storage_node/           # Storage Node sources
│   ├── storage_node.h
│   ├── storage_node.cpp
│   └── storage_node_main.cpp
├── common/                 # Core utilities
│   ├── config.h & .cpp     # config.txt Parser
│   ├── logger.h & .cpp     # Thread-safe logger
│   ├── portable_threads.h  # win32/pthread compatibility wrapper
│   ├── protocol.h          # Custom framing & ByteStream serializer
│   ├── sha256.h & .cpp     # Native cryptographic hash utility
│   └── socket_helper.h/cpp # Cross-platform socket wrapper
├── storage/                # Created storage directories for nodes
│   ├── node1/
│   ├── node2/
│   └── node3/
├── logs/                   # System runtime logs (minidfs.log)
├── README.md               # Documentation
├── Makefile                # Build configurations
└── config.txt              # Configuration file (ports, folders)
```

---

## Compilation

The project compiles on both **Linux/Ubuntu (WSL)** and **Windows (MinGW/GCC)**.

### Ubuntu / Linux / WSL
Make sure `g++` and `make` are installed:
```bash
sudo apt-get update
sudo apt-get install -y build-essential
```
Compile the project:
```bash
make
```

### Windows (Command Prompt / PowerShell)
Compile using `mingw32-make`:
```cmd
mingw32-make
```

Upon compilation, three executables are generated in the root directory:
1. `mdfs_server` (Metadata Server)
2. `mdfs_node` (Storage Node executable)
3. `mdfs_client` (CLI client interface)

---

## Execution Guide

To simulate a complete cluster, you should start the Metadata Server and three Storage Nodes in separate terminals, followed by the Client CLI.

### 1. Start the Metadata Server
```bash
# Linux/WSL
./mdfs_server config.txt

# Windows
.\mdfs_server.exe config.txt
```

### 2. Start the Three Storage Nodes
Open three separate terminals and launch:
```bash
# Node 1
./mdfs_node node1 config.txt

# Node 2
./mdfs_node node2 config.txt

# Node 3
./mdfs_node node3 config.txt
```

### 3. Start the Client CLI
In a fifth terminal:
```bash
# Linux/WSL
./mdfs_client config.txt

# Windows
.\mdfs_client.exe config.txt
```

---

## Client CLI Commands

Once the client is running, you can execute the following commands in the prompt:

* **Upload a File**:
  ```bash
  minidfs> upload /path/to/local/file.txt
  ```
  *Splits the file into 1 MB chunks, computes SHA-256 for each chunk, sends them to the allocated primary and replica nodes with retries and a progress bar, and finalizes with the MDS.*

* **Download a File**:
  ```bash
  minidfs> download file.txt [optional_destination_path]
  ```
  *Asks MDS for file layout, downloads chunks sequentially (falling back to replica nodes if primary is offline), verifies hashes, and rebuilds the file.*

* **List Files**:
  ```bash
  minidfs> list
  ```
  *Lists files successfully committed to MiniDFS.*

* **File Info**:
  ```bash
  minidfs> info file.txt
  ```
  *Prints the layout of a file, showing all chunk IDs, indexes, SHA-256 checksums, and their replicas.*

* **Storage Node Status**:
  ```bash
  minidfs> storage
  ```
  *Displays active status, total capacity, current used space, usage percentage, and the number of chunks stored on each node.*

* **Exit**:
  ```bash
  minidfs> exit
  ```

---

## Design Decisions

- **Custom Network Framing**: To prevent TCP packet fragmentation and boundary issues, every packet begins with a standard struct `MsgHeader` containing a 32-bit magic number (`0x4D444653`), an 8-bit message type, and a 32-bit payload size. The receiver reads the header first, then reads exactly `payload_size` bytes to deserialize the data.
- **Portability layer (`portable_threads.h`)**: MinGW GCC compilers on Windows sometimes lack standard C++11 `<thread>` and `<mutex>` support. We implemented a unified abstraction over Windows thread APIs (`CreateThread`, `CRITICAL_SECTION`) and Linux POSIX thread APIs (`pthread_create`, `pthread_mutex_t`), allowing clean, portable builds.
- **Load Balancing**: The MDS allocates chunks using a least-loaded algorithm. It keeps track of the active node status and sorts active storage nodes by the number of chunks they currently store, allocating the top 2 least loaded nodes.
- **Fault-Tolerance**: If a storage node fails during download, the client catches the socket connection failure, logs a warning, and immediately attempts to download the chunk from the alternative replica node. The download proceeds seamlessly.

---

## Future Improvements

1. **Automatic Replica Re-balancing**: If a node fails, the MDS detects the timeout, notices that some chunks now have only 1 replica, and instructs one of the active nodes holding a replica to copy the chunk to another active node to restore the Replication Factor of 2.
2. **Chunk Size Adjustments**: Dynamic chunk sizing rather than a fixed 1 MB block to optimize storage for smaller files.
3. **Directory Support**: Allow nested folder hierarchies instead of a flat file layout.
4. **Data Compression**: Support gzip/zstd compression on chunks before writing to disk.
