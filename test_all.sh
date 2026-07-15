#!/bin/bash

# MiniDFS Integration and Verification Test Script

# Colors for output
GREEN='\033[0;32m'
RED='\033[0;31m'
NC='\033[0m' # No Color

echo -e "${GREEN}=== Starting MiniDFS Verification Test ===${NC}"

# Cleanup previous test states
rm -f metadata.db logs/minidfs.log test_file.txt downloaded_file*.txt
rm -rf storage/node1 storage/node2 storage/node3
mkdir -p logs

# 1. Create a dummy test file of 2.5 MB (2560 KB)
echo -e "\nCreating 2.5 MB dummy file for upload test..."
dd if=/dev/urandom of=test_file.txt bs=1024 count=2560 2>/dev/null
ORIGINAL_HASH=$(sha256sum test_file.txt | awk '{print $1}')
echo "Original file SHA-256: $ORIGINAL_HASH"

# 2. Boot up Metadata Server
echo -e "\nBooting Metadata Server..."
./mdfs_server config.txt > logs/server.stdout 2>&1 &
MDS_PID=$!
sleep 1

# 3. Boot up 3 Storage Nodes
echo "Booting 3 Storage Nodes..."
./mdfs_node node1 config.txt > logs/node1.stdout 2>&1 &
NODE1_PID=$!
./mdfs_node node2 config.txt > logs/node2.stdout 2>&1 &
NODE2_PID=$!
./mdfs_node node3 config.txt > logs/node3.stdout 2>&1 &
NODE3_PID=$!

echo "Waiting for storage nodes to register..."
sleep 6 # Wait for registration heartbeats

# 4. Check Storage Node Status
echo -e "\nQuerying storage status..."
echo "storage" | ./mdfs_client config.txt

# 5. Upload File
echo -e "\nUploading file 'test_file.txt'..."
# We pipe the upload command and exit to the client
(echo "upload test_file.txt"; sleep 3; echo "exit") | ./mdfs_client config.txt

# 6. Verify replication on disk
echo -e "\nChecking replicated chunks in node storage directories:"
echo "Node 1 chunks:"
ls -la storage/node1 2>/dev/null || echo "None"
echo "Node 2 chunks:"
ls -la storage/node2 2>/dev/null || echo "None"
echo "Node 3 chunks:"
ls -la storage/node3 2>/dev/null || echo "None"

# 7. Query File Layout Info
echo -e "\nQuerying file layout metadata..."
(echo "info test_file.txt"; sleep 1; echo "exit") | ./mdfs_client config.txt

# 8. Download & Verify File
echo -e "\nDownloading file..."
(echo "download test_file.txt downloaded_file.txt"; sleep 3; echo "exit") | ./mdfs_client config.txt

DOWNLOAD_HASH=$(sha256sum downloaded_file.txt | awk '{print $1}')
echo "Downloaded file SHA-256: $DOWNLOAD_HASH"

if [ "$ORIGINAL_HASH" == "$DOWNLOAD_HASH" ]; then
    echo -e "${GREEN}[SUCCESS] Downloaded file matches original file!${NC}"
else
    echo -e "${RED}[FAILURE] File corruption detected during download!${NC}"
    exit 1
fi

# 9. Fault Tolerance Test: Kill Storage Node 1
echo -e "\n=== Simulating Node Failure (Killing Node 1) ==="
kill $NODE1_PID
sleep 2 # Let MDS failure detector and client register the offline status

echo "Querying storage status after Node 1 failure..."
echo "storage" | ./mdfs_client config.txt

echo -e "\nDownloading file again with Node 1 offline..."
(echo "download test_file.txt downloaded_file_replicated.txt"; sleep 3; echo "exit") | ./mdfs_client config.txt

REPLICATED_HASH=$(sha256sum downloaded_file_replicated.txt | awk '{print $1}')
echo "Downloaded replica file SHA-256: $REPLICATED_HASH"

if [ "$ORIGINAL_HASH" == "$REPLICATED_HASH" ]; then
    echo -e "${GREEN}[SUCCESS] Download with failed node succeeded and matches original!${NC}"
else
    echo -e "${RED}[FAILURE] Download failed during node outage!${NC}"
    exit 1
fi

# Cleanup processes
echo -e "\nShutting down MiniDFS Cluster..."
kill $MDS_PID $NODE2_PID $NODE3_PID 2>/dev/null
wait $MDS_PID $NODE2_PID $NODE3_PID 2>/dev/null

echo -e "\n${GREEN}=== Verification Test Completed Successfully! ===${NC}"
