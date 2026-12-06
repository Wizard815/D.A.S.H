# dash-gateway: one small container, no dependencies.
FROM golang:1.24.7-alpine AS build
WORKDIR /src
COPY go.mod ./
COPY *.go ./
RUN CGO_ENABLED=0 go build -trimpath -ldflags="-s -w" -o /dash-gateway .

FROM scratch
COPY --from=build /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/
COPY --from=build /dash-gateway /dash-gateway
USER 65532:65532
EXPOSE 8150
ENTRYPOINT ["/dash-gateway"]
