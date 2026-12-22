FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

# Stock, unaltered CalculiX, OpenFOAM, and Python worker runtime (zero vendored binaries)
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    curl \
    python3 \
    python3-pip \
    python3-venv \
    calculix-ccx \
    && rm -rf /var/lib/apt/lists/*

# Official OpenFOAM v2512 Debian repository
RUN curl -s https://dl.openfoam.com/add-debian-repo.sh | bash \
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
