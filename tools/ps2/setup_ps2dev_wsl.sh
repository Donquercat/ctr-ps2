#!/usr/bin/env bash
# Instala ps2dev (ee-gcc + ps2sdk + gsKit) en WSL2 Ubuntu y compila ctr_ps2.elf.
set -euo pipefail

echo "=== 1. Instalando dependencias base de Ubuntu ==="
sudo apt-get update
sudo apt-get install -y \
  build-essential git curl wget cmake ninja-build \
  bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev \
  zlib1g-dev libgsl-dev libncurses-dev pkg-config autoconf automake libtool

export PS2DEV=/usr/local/ps2dev
export PS2SDK="$PS2DEV/ps2sdk"
export GSKIT="$PS2DEV/gsKit"
export PATH="$PATH:$PS2DEV/bin:$PS2DEV/ee/bin:$PS2DEV/iop/bin:$PS2DEV/dvp/bin:$PS2SDK/bin"

if [ ! -d "$PS2DEV/ee" ]; then
  echo "=== 2. Clonando y compilando ps2dev/ps2dev (puede tardar ~20-40 min la primera vez) ==="
  sudo mkdir -p "$PS2DEV"
  sudo chown "$USER:$USER" "$PS2DEV"
  rm -rf /tmp/ps2dev-src
  git clone --depth 1 https://github.com/ps2dev/ps2dev.git /tmp/ps2dev-src
  (cd /tmp/ps2dev-src && ./build-all.sh)
fi

if ! grep -q "PS2DEV=/usr/local/ps2dev" ~/.bashrc; then
  cat <<'EOF' >> ~/.bashrc

# PS2DEV Toolchain
export PS2DEV=/usr/local/ps2dev
export PS2SDK=$PS2DEV/ps2sdk
export GSKIT=$PS2DEV/gsKit
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin:$PS2DEV/iop/bin:$PS2DEV/dvp/bin:$PS2SDK/bin
EOF
fi

echo "=== 3. Compilando ctr_ps2.elf ==="
make -f Makefile.ps2
echo "=== Listo: $(pwd)/ctr_ps2.elf ==="
