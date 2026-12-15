FROM ubuntu:24.04 AS build
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential cmake git pkg-config ca-certificates \
      libpqxx-dev libcurl4-openssl-dev nlohmann-json3-dev libasio-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY backend/ backend/
RUN cmake -S backend -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j"$(nproc)" \
    && ctest --test-dir build --output-on-failure

FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      ca-certificates libpqxx-7.8t64 libcurl4t64 \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=build /src/build/fx_server /app/fx_server
COPY frontend/ /app/frontend/
ENV FX_FRONTEND_DIR=/app/frontend PORT=8080
EXPOSE 8080
CMD ["/app/fx_server"]
