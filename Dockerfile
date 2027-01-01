ARG IDF_VERSION=v5.5.1
FROM espressif/idf:$IDF_VERSION

# Mark the firmware as a safe include directory for git
RUN git config --global --add safe.directory "*"

# Add Pillow to the build environment, and libpython for gdb's Python support
RUN bash -c "apt update && apt install -y python3-pillow libpython3.12 && apt clean"

# Copy the build script in and define that as the entrypoint
COPY scripts/build.sh /
ENTRYPOINT ["/opt/esp/entrypoint.sh", "/build.sh"]
