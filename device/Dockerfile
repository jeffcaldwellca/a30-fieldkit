FROM --platform=linux/arm/v7 alpine:3.22
RUN apk add --no-cache build-base linux-headers python3 \
    busybox-static dropbear dropbear-dbclient dropbear-scp dropbear-ssh nmap nmap-scripts nmap-nselibs \
    curl tmux nano ca-certificates-bundle file openssh-sftp-server rsync tor \
    tcpdump socat git e2fsprogs patchelf
WORKDIR /src
