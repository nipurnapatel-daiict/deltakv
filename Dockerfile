# Stage 1: Build binary
FROM gcc:13 AS builder
WORKDIR /app
COPY . .
RUN g++ -std=c++17 -O3 -Wall -Wextra -Iinclude \
    src/main.cpp src/protocol_parser.cpp src/storage_engine.cpp \
    src/disk_logger.cpp src/network_gateway.cpp -o deltakv_server

# Stage 2: Minimal runtime image (matches GCC 13 GLIBCXX_3.4.32)
FROM debian:trixie-slim
WORKDIR /data
COPY --from=builder /app/deltakv_server /usr/local/bin/deltakv_server
EXPOSE 8080
CMD ["deltakv_server", "8080", "/data/deltakv.aol"]
