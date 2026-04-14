# hostShmExample

## Scenario

In a single-machine environment where RDMA or other network-based transport protocols are unavailable, `host_shm` provides a shared-memory based communication mechanism between processes on the same host. This example demonstrates using `DistributedObjectStore` with the `host_shm` protocol for inter-process communication without requiring specialized hardware.

`hostShmExample` validates `DistributedObjectStore` with the `host_shm` protocol.

## Default mode

```bash
cd /root/memcache && bash example/python/hostShmExample/run_python_hostShmExample.sh
```

Default mode:

- builds the Python example
- configures `host_shm`
- sets DRAM size to `16MB`
- starts process IDs `0` and `1`
- runs the PUT/GET validation in both processes
- exits after success, or returns failure if either process fails

## Interactive mode

The launcher stays non-interactive by default. For an interactive session, pass `--interactive` after the launcher prepares the build and runtime environment:

```bash
cd /root/memcache && bash example/python/hostShmExample/run_python_hostShmExample.sh --interactive
```

If the runtime environment is already prepared, you can also start the Python script manually:

```bash
cd /root/memcache && python3 example/python/hostShmExample/hostShmExample.py --interactive
```

Commands:

```text
list
start <id>
start <start> <end>
kill <start> <end>
restart <start> <end>
quit
```

Interactive mode keeps the original behavior: no child process starts until you run `start`.

## Child process behavior

Each child process:

1. initializes `DistributedObjectStore`
2. writes test data with `put`
3. reads the same key with `get`
4. verifies the data
5. waits for cleanup in interactive mode or until the parent finishes validation and starts cleanup in default mode

## Notes

- valid process IDs: `0-127`
- `host_shm` does not require RDMA hardware
