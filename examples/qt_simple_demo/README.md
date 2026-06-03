# Qt Simple Demo

This mac-arm64 demo uses `pulselink_simple.h` to run a local server and client in
one Qt window. The server and client controls each choose their own Annex-B H264
file and PCM S16LE file. Either side can send H264 and PCM, and each stream can
be started or stopped independently. The peer decodes received H264 frames with
FFmpeg and renders them in the window. Received PCM is played through the
system audio output as 48 kHz mono S16LE.

Build:

```bash
make mac-arm64-lib qt-simple-demo
```

Run:

```bash
sdk/build/mac-arm64/qt_simple_demo/qt_simple_demo
```

Default flow:

1. Set the server `Listen Port`, then click `Server Start`.
2. Set the client `Connect IP` and `Port`, then click `Client Connect`.
3. Choose H264/PCM files in the Server or Client section.
4. Click `Client Send Video` or `Server Send Video` to start sending H264.
5. Click `Client Send Audio` or `Server Send Audio` to start sending PCM.
6. Confirm the peer video panel renders decoded frames and the peer side plays received PCM.

Default media files:

```text
Server H264: examples/media/1080p30fps.h264
Client H264: examples/media/1080p30fps.h264
Server PCM:  examples/media/server_to_client_numbers_10s.pcm
Client PCM:  examples/media/client_to_server_pcm_audio_testing_10s.pcm
```

Each media send button is a start/stop toggle. After sending starts, the button
text changes to `Stop Send Video` or `Stop Send Audio`; clicking it again stops
only that media stream and keeps the connection alive. H264 and PCM both loop
from the selected file until stopped. PCM is paced by media time using 20 ms
source chunks; the Simple API may split those chunks into 10 ms RTP payloads
internally. If no PCM file is selected, the demo sends silence at the same
interval.

The status area shows:

```text
Total  sent:<frames>/<bytes>  recv:<frames>/<bytes>
Video  H264 <decoded-resolution>  sent:<fps> <kbps>  recv:<fps> <kbps>
Audio  PCM 48k mono S16LE  sent:<pkt/s> <kbps>  recv:<pkt/s> <kbps>
```

The resolution is derived by the demo after H264 decode. The SDK itself does
not decode and does not know video resolution.

For local testing, keep `Connect IP` as `127.0.0.1` and set the client `Port` to
the same value as the server `Listen Port`.
`Server Disconnect` closes the current client connection while keeping the
server listening. `Server Stop` stops listening and releases the server handle.
