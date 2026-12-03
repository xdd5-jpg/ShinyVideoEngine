# Changelog

## v1.0.0
- Initial release of Shiny Video Engine.
- 5-tier quality pipeline (`LOW`, `MEDIUM`, `HIGH`, `ULTRA`, `MAX`).
- Native streaming GIF89a, PNG, BMP, PPM, Image Sequence, Y4M, and Android `AMediaCodec` MP4 decoding.
- Verified `.gmd` export with gzip + URL-safe Base64 and round-trip integrity checks.
- Chunked long-video processing with checkpointing, cancel, and resume.
