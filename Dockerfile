# ---- build stage (Linux => exercises the epoll backend) ----
FROM debian:bookworm-slim AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
        g++ cmake make ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY CMakeLists.txt ./
COPY include ./include
COPY src ./src
COPY tests ./tests

RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j "$(nproc)" \
    && ctest --test-dir build --output-on-failure

# ---- runtime stage (minimal) ----
FROM debian:bookworm-slim AS runtime

RUN apt-get update && apt-get install -y --no-install-recommends \
        libstdc++6 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 10001 celerity

WORKDIR /app
COPY --from=build /src/build/bin/celerity /usr/local/bin/celerity
COPY public ./public

USER celerity
EXPOSE 8080

# 0.0.0.0 so the server is reachable from outside the container.
ENTRYPOINT ["celerity"]
CMD ["--host", "0.0.0.0", "--port", "8080", "--public-dir", "/app/public", "--log-level", "info"]
