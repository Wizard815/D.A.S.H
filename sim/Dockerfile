# What the simulator needs to build, so a run can have its network off:
#   docker build -t dash-sim-tools sim/
# Then: python3 sim/workshop.py --image dash-sim-tools --offline
FROM python:3.12
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends libcjson-dev
COPY fetch-deps.sh /tmp/
RUN sh /tmp/fetch-deps.sh /opt/sim-deps
