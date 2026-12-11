FROM alpine:3.20
RUN apk add --no-cache util-linux
ENV SHARED_DIR=/shared
VOLUME ["/shared"]
COPY script.sh /script.sh
RUN chmod +x /script.sh
ENTRYPOINT ["/script.sh"]