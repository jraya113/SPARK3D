# ubuntu:24.04, pinned by digest. To update it, run: docker buildx imagetools inspect ubuntu:24.04
FROM ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09

ENV DEBIAN_FRONTEND=noninteractive

# Stock, unaltered CalculiX, OpenFOAM, and Python worker runtime (zero vendored binaries)
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    curl \
    gnupg \
    python3 \
    python3-pip \
    python3-venv \
    calculix-ccx \
    && rm -rf /var/lib/apt/lists/*

# Official OpenFOAM v2512 Debian repository
# (These are the steps of the vendor's add-debian-repo.sh. They are written out so that no
# downloaded script runs as root, and the key is trusted for this repository only.)
RUN curl -fsSL https://dl.openfoam.com/pubkey.gpg -o /tmp/openfoam.asc \
    && gpg --dearmor -o /usr/share/keyrings/openfoam.gpg /tmp/openfoam.asc \
    && rm /tmp/openfoam.asc \
    && echo "deb [arch=$(dpkg --print-architecture) signed-by=/usr/share/keyrings/openfoam.gpg] https://dl.openfoam.com/repos/deb noble main" \
        > /etc/apt/sources.list.d/openfoam.list \
    && apt-get update \
    && apt-get install -y --no-install-recommends openfoam2512-default \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY requirements.txt /app/requirements.txt
RUN pip3 install --no-cache-dir --break-system-packages -r /app/requirements.txt

COPY worker_server.py /app/worker_server.py

ENV SPARK3D_JOBS_DIR=/var/spark3d/jobs
# Solver input is untrusted: run as an unprivileged user that owns only the jobs directory.
RUN useradd --uid 10001 --user-group --no-create-home --shell /usr/sbin/nologin spark3d \
    && mkdir -p "${SPARK3D_JOBS_DIR}" \
    && chown spark3d:spark3d "${SPARK3D_JOBS_DIR}"
USER spark3d

# SPARK3D_WORKER_TOKEN must be passed at run time; the worker refuses to start without it.
EXPOSE 8080
CMD ["uvicorn", "worker_server:app", "--host", "0.0.0.0", "--port", "8080"]
