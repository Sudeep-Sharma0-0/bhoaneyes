# bhoaneyes

`bhoaneyes` captures pose keypoints at an edge device and sends signed batches to a gRPC backend. The backend authenticates registered devices, verifies the batch signatures, acknowledges accepted batches, and persists them in SQLite.

## Requirements

The build currently targets Linux and requires CMake 3.20+, a C++17 compiler, and these development libraries/tools:

- OpenSSL
- Protocol Buffers (`protoc`) and gRPC C++ (including `grpc_cpp_plugin`)
- SQLite3
- OpenCV (`core` and `imgproc`)
- GStreamer (`gstreamer-1.0`, `gstreamer-app-1.0`, and `gstreamer-video-1.0`)
- `pkg-config` and pthreads

For Debian/Ubuntu, install the corresponding packages (for example `build-essential`, `cmake`, `pkg-config`, `libssl-dev`, `protobuf-compiler`, `protobuf-compiler-grpc`, `libprotobuf-dev`, `libgrpc++-dev`, `libsqlite3-dev`, `libopencv-dev`, `libgstreamer1.0-dev`, and `libgstreamer-plugins-base1.0-dev`). Package names may vary by distribution.

HailoRT and a compatible YOLOv8-pose `.hef` model are needed for live Hailo camera inference. Without HailoRT the project still builds, but live inference is unavailable; keypoint replay can be used to exercise transport without a camera or accelerator.

## Build

```sh
git clone https://github.com/Sudeep-Sharma0-0/bhoaneyes.git
cd bhoaneyes
./build.sh
```

This creates `build/bhoaneyes_backend`, `build/bhoaneyes_edge`, and `build/bhoaneyes_keygen`. Build options include `./build.sh --debug`, `./build.sh --release`, `./build.sh --clean`, and `./build.sh --jobs N`.

## Register an edge device

Each edge device needs its own UUID and Ed25519 key pair. Generate them on the edge device (or another trusted machine):

```sh
./build/bhoaneyes_keygen \
  --private-key-out keys/edge.key \
  --public-key-out keys/edge.pub \
  --registry-line-out /tmp/edge-device.conf >/dev/null
```

The private key file is created with owner-only permissions. Keep `keys/edge.key` secret and never copy it to the backend or commit it. The generated registry line contains the device UUID and public key; securely copy **only that line** to the backend and add it to `config/devices.conf` (one device per line). The backend requires a non-empty registry. The UUID is the first field in the registry line and must also be passed to the edge process as `--device-id`.

## Run the receiver (backend)

On the receiver machine, clone and build the repository as above. Create the device registry from the example, then add the edge device's public registry line:

```sh
cp config/devices.conf.example config/devices.conf
# Add the generated '<device-uuid> <public-key-hex>' line to config/devices.conf
mkdir -p data
./build/bhoaneyes_backend \
  --listen 0.0.0.0:50051 \
  --db data/batches.db \
  --devices config/devices.conf
```

The backend listens for the `SkeletonTelemetryService` gRPC service on port `50051` by default. Allow inbound TCP traffic to that port from the edge device. The backend performs a signed handshake, checks that the device UUID is registered, verifies signed keypoint batches, sends an acknowledgement for each batch, and stores accepted batches in the SQLite database. The protocol is defined in [`proto/skeleton_telemetry.proto`](proto/skeleton_telemetry.proto).

The current backend uses **insecure gRPC credentials (no TLS)**. Run it only on a trusted network or protect the connection with an appropriately secured network tunnel and firewall rules. This repository provides batch ingestion and persistence, not a separate API for downstream clients to query or subscribe to stored keypoints.

## Run the edge sender

For live camera inference, provide a HailoRT-enabled build, a compatible HEF model, and a camera accessible to the process:

```sh
./build/bhoaneyes_edge \
  --server RECEIVER_HOST:50051 \
  --device-id DEVICE_UUID \
  --private-key keys/edge.key \
  --model models/yolov8.hef
```

Replace `RECEIVER_HOST`, `DEVICE_UUID`, and the model path with your values. The default camera is `/dev/video0`; use `--camera`, `--width`, `--height`, `--fps`, and `--jpeg 0|1` to configure capture. Use Ctrl-C to stop gracefully. `./build/bhoaneyes_edge --help` lists all supported options.

To test the sender without a camera or Hailo device, replay keypoints from a text file instead. Each non-comment line contains `frame_seq capture_timestamp_ns bbox_confidence` followed by zero or more `joint_id:x:y:confidence` tokens. Frame sequence numbers must increase; coordinates and confidence values are normalized to `[0,1]`, and COCO-17 joint IDs are `0` through `16`.

```sh
cat >/tmp/keypoints.txt <<'EOF'
1 1735689600000000000 0.95 0:0.50:0.50:0.99 1:0.52:0.48:0.90
2 1735689600033333333 0.00
EOF

./build/bhoaneyes_edge \
  --server RECEIVER_HOST:50051 \
  --device-id DEVICE_UUID \
  --private-key keys/edge.key \
  --keypoints /tmp/keypoints.txt
```

A frame with no detected person should have `bbox_confidence` set to `0` and no keypoint tokens. The sender batches frames (30 by default), streams them to the backend, and reports send/acknowledgement status in its logs. The backend logs accepted or rejected batches; its SQLite database is at `data/batches.db` unless `--db` specifies another path.
