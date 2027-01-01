# The board bench as a Workshop station (README.md). Built from the repo's
# root: Station button, this repo, build file sim/station.Dockerfile, with
# network on and the saved settings "bench".
FROM python:3.12
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends libcjson-dev
COPY sim/fetch-deps.sh /tmp/
RUN sh /tmp/fetch-deps.sh /opt/sim-deps
COPY . /app
WORKDIR /app/sim
RUN make -j2 DEPS=/opt/sim-deps
EXPOSE 8091
ENTRYPOINT ["python3", "-u", "bench.py", "--no-usb", "--host", "0.0.0.0"]
