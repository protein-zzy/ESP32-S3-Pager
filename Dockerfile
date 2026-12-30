FROM node:24-alpine
WORKDIR /app
COPY server.mjs ./
COPY public/ public/
RUN mkdir /data && chown node:node /data
ENV BB_DATA=/data BB_HOST=0.0.0.0
USER node
EXPOSE 8787
CMD ["node","server.mjs"]
