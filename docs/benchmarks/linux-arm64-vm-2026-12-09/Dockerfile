FROM debian:stable-slim
RUN apt-get update && apt-get install -y --no-install-recommends gcc clang cmake ninja-build pkg-config \
    libfreetype-dev libfontconfig-dev libwayland-dev libxkbcommon-dev wayland-protocols ncurses-bin \
    fonts-dejavu-core python3 git ca-certificates && rm -rf /var/lib/apt/lists/*
