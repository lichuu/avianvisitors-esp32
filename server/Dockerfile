# Render host for the ESP32 AvianVisitors frame: upstream's frame/ code plus
# the headless Chromium it screenshots with, and upstream's website on PHP.
FROM python:3.12-slim-bookworm

# Pinned so the collage and its change signature only move when you choose.
ARG AVIAN_REF=e76211ca002666fb0eaafc96121f189af71265e6

RUN apt-get update \
 && apt-get install -y --no-install-recommends git ca-certificates tzdata \
      php-cli php-sqlite3 php-curl php-mbstring \
 && rm -rf /var/lib/apt/lists/*

# playwright matches upstream's frame/requirements-shoot.txt.
ENV PLAYWRIGHT_BROWSERS_PATH=/opt/pw-browsers
RUN pip install --no-cache-dir playwright==1.62.0 "Pillow>=10,<12" \
 && playwright install --with-deps chromium

RUN git init -q /opt/AvianVisitors \
 && cd /opt/AvianVisitors \
 && git fetch -q --depth 1 https://github.com/Twarner491/AvianVisitors "$AVIAN_REF" \
 && git checkout -q FETCH_HEAD \
 && rm -rf .git

# The website's detections database lives where upstream's PHP expects it
# (a volume), and its name in BirdNET-Pi's config file.
# Upstream's PHP also insists on the lock file its installer creates: owned by
# root, group "caddy", and readable by the web server's user.
RUN useradd --create-home --uid 1000 birdframe \
 && useradd --system --user-group caddy && usermod -aG caddy birdframe \
 && mkdir -p /var/lib/avian-visitors && touch /var/lib/avian-visitors/educators.lock \
 && chown root:caddy /var/lib/avian-visitors/educators.lock \
 && chmod 0660 /var/lib/avian-visitors/educators.lock \
 && rm -rf /opt/AvianVisitors/scripts \
 && mkdir /data /config /etc/birdnet /opt/AvianVisitors/scripts \
 && chown birdframe /data /config /etc/birdnet /opt/AvianVisitors/scripts
USER birdframe
# Upstream keeps its cache and bundles under ~/.birdframe.
ENV HOME=/data PYTHONUNBUFFERED=1
WORKDIR /app
COPY panel.py settings.py website.py app.py ui.html ./

EXPOSE 8099 8098
CMD ["python", "app.py"]
