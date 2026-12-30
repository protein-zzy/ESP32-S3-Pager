# 信铃 · 部署和联调


这是独立的个人消息服务。路由器、电脑、云主机三选一作为主库。各自新建的数据卷互不同步。

## A　路由器 Docker 试运行

1. 在管理页面检查 Docker 是否已运行、CPU 是否为 x86_64 或 ARM64、Docker 根目录所在盘是否有足够空间。建议至少留出 300 MB 磁盘及 200 MB 空闲内存，优先外置持久盘。不要将数据库放在临时内存盘。若未安装 Docker 或仅支持 MIPS，建议先用电脑方案。
2. 在仓库根目录执行 `tar -czf espbb.tar.gz router.sh server.mjs public`，将 espbb.tar.gz 上传至路由器持久盘新目录，打开路由器终端，进入该目录，解压并运行。示例地址请替换为路由器 LAN 地址。Docker 必须能拉取 node:24-alpine。无需 Compose。

```sh
tar -xzf espbb.tar.gz
sh router.sh 192.168.1.10 8787
docker logs espbb-trial
docker exec espbb-trial cat /data/admin.key
```

3. 访问 http://192.168.1.10:8787 ，用上一步最后一行密钥登录。命令行显示 HTTP 200 只代表容器内部通过，仍需从同 Wi-Fi 的手机检查能否访问。仅在可信内网测试明文 HTTP，勿向 WAN 转发端口。部分路由器不支持容器资源限制，请检查日志和内存情况。
4. 纯图形界面可在 Docker 中新建容器。选择镜像 node:24-alpine、工作目录 /app、启动命令 node server.mjs、环境 BB_HOST=0.0.0.0 和 BB_DATA=/data。映射局域网 IP 的 TCP 8787 至容器 8787。将已解压目录中的 server.mjs、public 分别只读挂载至 /app/server.mjs、/app/public，命名卷 espbb_trial_data 读写挂载 /data。关闭特权和主机网络。若界面不支持指定监听 IP，优先用脚本。
5. 试运行默认不开机启动。验证后可执行 `docker update --restart unless-stopped espbb-trial`。暂停用 `docker stop espbb-trial`，恢复用 `docker start espbb-trial`。停止后执行 `docker rm espbb-trial` 仅移除该容器，保留数据卷。不要移除卷。升级前停止服务，用 `docker cp espbb-trial:/data ./bb-backup` 备份到空目录，妥善保管密钥和数据库。

## B　电脑本地或局域网

使用近期 Node.js 24，支持 node:sqlite。解压后在项目目录打开 PowerShell。第一次先测试，再运行。

```powershell
node test.mjs
node server.mjs
```

打开 http://127.0.0.1:8787 ，另开同目录终端用 `Get-Content data/admin.key` 读取登录密钥。Ctrl+C 停止。要允许其他设备连接，先将 `$env:BB_HOST='192.168.1.1000'` 改成电脑自己的局域网 IP 并执行，再启动。防火墙仅允许可信子网。HTTPS 可同时指定 BB_CERT 和 BB_KEY 为证书链和私钥路径。也可用 Docker Compose，将 .env 写成 LAN_IP=电脑局域网地址，再执行 `docker compose up -d --build` 和 `docker compose exec bb cat /data/admin.key`。

## C　云服务器 HTTPS

准备 Linux 主机、Docker Engine 和 Compose v2，域名 A 记录解析到主机，如有 AAAA 也应正确。放行 TCP 80、443，确保端口空闲。不要对公网直接发布 8787。解压到新目录，替换示例域名。

```sh
printf 'DOMAIN=bb.example.com\n' > .env
docker compose -f cloud.yaml config
docker compose -f cloud.yaml up -d --build
docker compose -f cloud.yaml ps
docker compose -f cloud.yaml logs --tail=50 proxy
docker compose -f cloud.yaml exec bb cat /data/admin.key
curl -I https://bb.example.com/v1/feed
```

未授权请求预期 401。在浏览器访问 https://bb.example.com 并核验证书。Caddy 自动申请和续签，应用不发布宿主机端口。不要在同一目录同时启动两种 Compose。更新前用 `docker compose -f cloud.yaml stop bb` 和 `docker compose -f cloud.yaml cp bb:/data ./bb-backup` 备份整个数据目录。恢复到空库前停止应用，恢复目录所有权为容器 node 用户。勿用 down -v。个人版仅有密钥鉴权，无多用户隔离，公网长期使用建议限制管理入口来源并配置限流。不要分享管理员密钥。密钥丢失可在维护窗口更换 /data/admin.key 为新随机 48 位十六进制串并重启。备份回滚后清除设备旧缓存和离线队列。

参考 [Caddy 自动 HTTPS](https://caddyserver.com/docs/automatic-https) 和 [Compose 环境配置](https://docs.docker.com/compose/how-tos/environment-variables/variable-interpolation/)。

## D　两台 ESP32 接入

后台「设备」为每台签发独立 ESP32 密钥。首次 GET /v1/feed，从响应读取 feed_id、事务 id 和 version。之后约每 15 秒轮询，可原样回传 If-None-Match，304 继续用缓存。每次请求都带 Authorization: Bearer 设备密钥。时间使用 UTC。快照最多 32 条未过期事务，含完成和取消项。过期项只在后台保留，删除后下次全量同步移除。超限时删除无用记录。

```sh
curl -H "Authorization: Bearer $DEVICE_TOKEN" "$BASE/v1/feed"
curl -H "Authorization: Bearer $DEVICE_TOKEN" -H 'Content-Type: application/json' \
  -d '{"feed_id":"personal-替换","id":"替换","expected_version":1,"op_id":"desk-001"}' "$BASE/v1/complete"
```

先设置 BASE 为站点根地址，DEVICE_TOKEN 为对应密钥。每次新操作使用新 op_id，失败重试复用。200 后重新取快照。409 版本冲突需刷新复核，410 已取消、过期或删除，401 检查密钥。B 机下一轮收到 done 停止响铃。后台约 10 秒刷新。同步为轮询，离线期间无法立即停止。
