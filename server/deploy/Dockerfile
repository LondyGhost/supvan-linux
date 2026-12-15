# 硕方 T50Pro 打印服务 —— 容器镜像（Go 版，静态二进制）
#
#   docker build -t t50 -f deploy/Dockerfile .
#   docker run -d --name t50 --restart=always \
#       --device /dev/hidraw0 -e T50_AUTH=<密钥> \
#       -p 127.0.0.1:8848:8848 t50
#
# 镜像约 25MB：只有静态二进制 + 中文字体。
# 必须把打印机的 hidraw 节点映射进容器，否则找不到设备。

FROM alpine:3.20

# 中文字体：渲染模板必需（约 10MB）
RUN apk add --no-cache font-wqy-zenhei tzdata

ENV TZ=Asia/Shanghai \
    T50_ADDR=0.0.0.0 \
    T50_PORT=8848 \
    T50_DATA=/data

COPY dist/t50-linux-amd64 /usr/local/bin/t50
RUN chmod +x /usr/local/bin/t50 && mkdir -p /data
VOLUME ["/data"]

EXPOSE 8848

HEALTHCHECK --interval=30s --timeout=5s --start-period=3s \
    CMD wget -qO- http://127.0.0.1:8848/api/health || exit 1

ENTRYPOINT ["/usr/local/bin/t50"]
CMD ["serve"]
