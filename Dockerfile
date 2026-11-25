FROM rust:1-bookworm AS supervisor-build
WORKDIR /work
COPY supervisor/ .
RUN make -B test

FROM eclipse-temurin:21-jre-noble AS supervisor
COPY --from=supervisor-build /work/overworldd /usr/local/bin/
RUN mkdir -p /data/servers /data/backups /run/overworld && chown -R 1000:1000 /data /run/overworld
WORKDIR /data/servers
USER 1000:1000
ENTRYPOINT ["overworldd", "/run/overworld/control"]

FROM node:22-bookworm AS web
WORKDIR /work
COPY frontend/package*.json .
RUN npm ci
COPY frontend/ .
RUN npm run build

FROM rust:1-bookworm AS api-build
WORKDIR /work
COPY backend/ .
RUN cargo build --locked

FROM debian:bookworm-slim AS api
WORKDIR /app
COPY --from=api-build /work/target/debug/overworld /usr/local/bin/
COPY --from=web /work/dist public
USER 1000:1000
ENTRYPOINT ["overworld"]
