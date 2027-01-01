# The USB helper for a server: the bench with no emulator (README.md).
#   cp .env.example .env && docker compose up -d --build
FROM python:3.12-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends adb && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY bench.py server.py page.html ./
ENTRYPOINT ["python3", "-u", "bench.py", "--no-sim", "--host", "0.0.0.0"]
