FROM ubuntu:24.04 AS builder
RUN apt-get update && apt-get install -y --no-install-recommends cmake g++ make \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build --parallel 2 \
    && ctest --test-dir build --output-on-failure

FROM ubuntu:24.04
RUN useradd --create-home --uid 10001 minikv
COPY --from=builder /src/build/minikv_server /usr/local/bin/minikv_server
RUN mkdir -p /data && chown minikv:minikv /data
USER minikv
VOLUME ["/data"]
EXPOSE 7379
HEALTHCHECK --interval=10s --timeout=3s --start-period=3s --retries=3 \
    CMD bash -c 'exec 3<>/dev/tcp/127.0.0.1/7379 && printf "STATS\n" >&3 && grep -q "live_keys=" <&3'
ENTRYPOINT ["/usr/local/bin/minikv_server", "7379", "/data"]
