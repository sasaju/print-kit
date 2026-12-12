FROM debian:10-slim AS builder

ARG VERSION=0.1.0
ENV DEBIAN_FRONTEND=noninteractive
ENV QT_SELECT=qt5

# Debian 10 (buster) reached EOL and moved to archive.debian.org.
# Matches UnionTech OS Desktop 20 Pro (eagle): glibc 2.28 + Qt 5.11.3.
RUN printf 'deb http://archive.debian.org/debian buster main\ndeb http://archive.debian.org/debian-security buster/updates main\n' > /etc/apt/sources.list \
    && apt-get -o Acquire::Check-Valid-Until=false update \
    && apt-get install -y --no-install-recommends \
       build-essential \
       cmake \
       dpkg-dev \
       qtbase5-dev \
       libcups2-dev \
       librsvg2-bin \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . /src

RUN sed -i 's/\r$//' /src/packaging/build-deb.sh \
    && chmod +x /src/packaging/build-deb.sh \
    && /src/packaging/build-deb.sh "${VERSION}"

FROM scratch AS export
COPY --from=builder /out/*.deb /
COPY --from=builder /out/*.tar.gz /
