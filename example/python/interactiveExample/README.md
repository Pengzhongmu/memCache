# Interactive Process Manager Example

Interactive tool for managing DistributedObjectStore processes with full lifecycle control.

## Features

- **Dynamic Process Management**: Start any process ID from 0 to 127
- **Manual Process Control**: Start processes only when you need them
- **Flexible Lifecycle**: Start/kill/restart individual or ranges of processes
- **Full Initialization**: Each process initializes DistributedObjectStore and validates PUT/GET operations
- **Real-time Monitoring**: List process status at any time

## Quick Start

```bash
# Start the interactive manager (no command-line arguments needed)
cd /root/memcache && bash example/python/interactiveExample/run_python_interactiveExample.sh
```

## Interactive Commands

```
list                  - List all running processes
start <id>            - Start a single process by ID
start <start> <end>   - Start processes in range [start, end]
kill <start> <end>    - Kill processes in range [start, end]
restart <start> <end> - Restart processes in range [start, end]
quit                  - Exit and cleanup all processes
```

## Usage Examples

```bash
>>> start 0           # Start process 0
>>> start 5 10        # Start processes 5, 6, 7, 8, 9, 10
>>> list              # View all process status
>>> kill 5 7          # Kill processes 5, 6, 7
>>> restart 5 7       # Restart processes 5, 6, 7
>>> quit              # Exit
```

## Process Behavior

Each child process:
1. Initializes `DistributedObjectStore` with its device ID
2. Executes a PUT operation with test data
3. Executes a GET operation to validate data integrity
4. Reports SUCCESS or ERROR
5. Waits for commands until explicitly killed

## Configuration

The launcher script automatically:
- Builds the project with `cmake-build-debug-test`
- Configures `host_shm` protocol (no RDMA hardware required)
- Sets DRAM size to 32MB
- Links all necessary Python bindings

## Notes

- Valid process IDs: 0-127
- Processes can be started/stopped independently
- Each process validates data integrity on startup
- All processes are cleaned up on `quit`
