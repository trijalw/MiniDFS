# MiniDFS Makefile

CXX = g++
CXXFLAGS = -std=c++11 -Wall -Wextra -O2 -I.

# OS detection
ifeq ($(OS),Windows_NT)
    LIBS = -lws2_32
    EXE_EXT = .exe
    RM = del /Q /F
    CLEAN_CMD = del /Q /F common\*.o metadata_server\*.o storage_node\*.o client\*.o mdfs_server.exe mdfs_node.exe mdfs_client.exe 2>NUL || exit 0
else
    LIBS = -pthread
    EXE_EXT =
    RM = rm -f
    CLEAN_CMD = rm -f common/*.o metadata_server/*.o storage_node/*.o client/*.o mdfs_server mdfs_node mdfs_client
endif

COMMON_OBJS = common/sha256.o common/logger.o common/socket_helper.o common/config.o
MDS_OBJS = metadata_server/metadata_server.o metadata_server/metadata_server_main.o
NODE_OBJS = storage_node/storage_node.o storage_node/storage_node_main.o
CLIENT_OBJS = client/client.o client/client_main.o

MDS_EXE = mdfs_server$(EXE_EXT)
NODE_EXE = mdfs_node$(EXE_EXT)
CLIENT_EXE = mdfs_client$(EXE_EXT)

all: $(MDS_EXE) $(NODE_EXE) $(CLIENT_EXE)

$(MDS_EXE): $(COMMON_OBJS) $(MDS_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LIBS)

$(NODE_EXE): $(COMMON_OBJS) $(NODE_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LIBS)

$(CLIENT_EXE): $(COMMON_OBJS) $(CLIENT_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LIBS)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	$(CLEAN_CMD)
