# Render host for the ESP32 AvianVisitors frame: upstream's frame/ code plus
# the headless Chromium it screenshots with, and upstream's website.
FROM python:3.12-slim-bookworm

# Pinned so the collage and its change signature only move when you choose.
ARG AVIAN_REF=e76211ca002666fb0eaafc96121f189af71265e6

RUN apt-get update \
 && apt-get install -y --no-install-recommends git ca-certificates tzdata \
 && rm -rf /var/lib/apt/lists/*

# playwright matches upstream's frame/requirements-shoot.txt. soundfile and
# numpy are for bringing quiet recordings up to a level you can hear.
ENV PLAYWRIGHT_BROWSERS_PATH=/opt/pw-browsers
RUN pip install --no-cache-dir playwright==1.62.0 "Pillow>=10,<12" "soundfile>=0.12,<1" "numpy>=2,<3" \
 && playwright install --with-deps chromium

RUN git init -q /opt/AvianVisitors \
 && cd /opt/AvianVisitors \
 && git fetch -q --depth 1 https://github.com/Twarner491/AvianVisitors "$AVIAN_REF" \
 && git checkout -q FETCH_HEAD \
 && rm -rf .git

# Upstream's bundle installer reads its vendored catalog only if the user
# running it owns the file (on the Pi it runs as root); tools/build_pack.py
# runs it here as birdframe.
RUN useradd --create-home --uid 1000 birdframe && mkdir /data /config \
 && chown birdframe /data /config /opt/AvianVisitors/frame/vendor/catalog-v1.json
USER birdframe
# Upstream keeps its cache and bundles under ~/.birdframe.
ENV HOME=/data PYTHONUNBUFFERED=1
WORKDIR /app
COPY panel.py settings.py website.py clean.py reports.py app.py ui.html overlay.html debug.html ./

EXPOSE 8099 8098
CMD ["python", "app.py"]
