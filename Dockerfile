# PRISM full artifact image: the QEMU software stack (CHERI-QEMU with the HAM
# model, CheriBSD with /dev/tee, the HMM firmware, the SGX-compatible runtime,
# every example enclave, Juliet) AND the three cycle-accurate Bluesim cores of
# Table II (CHERI-Toooba baseline, PICASSO, PRISM) in one image. Everything in
# README.md except the Tamarin proofs (Dockerfile.tamarin, different base
# image) runs here.
#
# If you only need one half, Dockerfile.qemu (software stack, ~5 h, ~45 GB)
# and Dockerfile.experiment (Bluesim cores, ~3 h, ~25 GB) build the same
# things separately with the same paths and environment variables.
#
# Conventions (the artifact lint checks for them):
#   * pinned base image, every clone pinned to a commit in the same RUN
#   * local changes to upstream projects applied from ./patches with git apply
#   * expensive builds first, artifact scripts COPYed last
#   * non-root user with passwordless sudo
#
# Build time: ~8 h on a 16-core host. Disk: ~65 GB free needed while
# building (intermediate LLVM/CheriBSD/QEMU trees); ~28 GB final image.

FROM ubuntu:focal

ENV TZ=UTC
ARG DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y \
    locales curl wget git vim build-essential unzip pkg-config tzdata \
    python3 python3-setuptools python3-pip autoconf automake libtool-bin \
    cmake ninja-build flex bison texinfo zlib1g-dev libglib2.0-dev \
    libpixman-1-dev libarchive-dev libarchive-tools libbz2-dev libzstd-dev \
    libssl-dev libattr1-dev libcap-ng-dev bc time sudo openssh-client \
    software-properties-common samba libtcl8.6 libelf-dev \
    && locale-gen en_US.UTF-8 && rm -rf /var/lib/apt/lists/*

ENV LANG=en_US.UTF-8 LANGUAGE=en_US.UTF-8 LC_ALL=en_US.UTF-8

RUN pip3 install pyyaml "cmake>=3.20"

ARG USERNAME=ubuntu
ARG USER_UID=1000
ARG USER_GID=$USER_UID
RUN adduser --uid $USER_UID --disabled-password $USERNAME && \
    echo "$USERNAME ALL=(ALL) NOPASSWD: ALL" > /etc/sudoers.d/no-passwd && \
    chmod 0440 /etc/sudoers.d/no-passwd
USER $USERNAME
WORKDIR /home/$USERNAME

# ---------------------------------------------------------------------------
# Part 1: Bluesim cores (Bluespec_simulation.md). Built first, with the
# distribution gcc: the Bluesim C++ backend is only validated with it, while
# CHERI-QEMU below needs clang (installed afterwards).
# ---------------------------------------------------------------------------
# Bluespec compiler (release tarball) + bsc-contrib libraries.
ADD --chown=$USERNAME:$USERNAME https://github.com/B-Lang-org/bsc/releases/download/2024.07/bsc-2024.07-ubuntu-20.04.tar.gz ./
RUN tar xzf bsc-2024.07-ubuntu-20.04.tar.gz && rm bsc-2024.07-ubuntu-20.04.tar.gz
ENV PATH="$PATH:/home/$USERNAME/bsc-2024.07-ubuntu-20.04/bin/"
RUN git clone https://github.com/B-Lang-org/bsc-contrib.git && \
    cd bsc-contrib && git checkout 17e029843cefb3421913d630b2984a1591d2cb8c && \
    make PREFIX=/home/$USERNAME/bsc-2024.07-ubuntu-20.04/

RUN mkdir -p /home/$USERNAME/cheri
WORKDIR /home/$USERNAME/cheri

# PICASSO's CHERI-Toooba fork. Its history contains the upstream CHERI-Toooba
# commit a8299cfc01896 that both PICASSO and PRISM build on, so the baseline
# core is built from that commit of the same clone.
RUN git clone https://github.com/coloredcapabilities/colored-toooba.git Toooba && \
    cd Toooba && git checkout -q a8299cfc01896 && git submodule update --init --recursive
ENV TOOOBA_ROOT=/home/$USERNAME/cheri/Toooba
# Python 3.8 compatibility fix in the Toooba test runner (from the PICASSO artifact).
RUN sed -i 's/if len (argv \[j:\]) != 0 and isdecimal (argv \[j\]):/if len (argv [j:]) != 0 and argv[j].isdecimal():/; s/if len(argv\[j:\]) != 0 and isdecimal (argv\[j\]):/if len(argv[j:]) != 0 and argv[j].isdecimal():/' \
    $TOOOBA_ROOT/Tests/Run_regression.py $TOOOBA_ROOT/Tests/Run_benchmarks.py 2>/dev/null || true

WORKDIR $TOOOBA_ROOT/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim

# 1) CHERI-Toooba baseline
RUN make compile && make simulator && \
    cp exe_HW_sim exe_HW_sim_baseline && cp exe_HW_sim.so exe_HW_sim_baseline.so
ENV SIM_BASELINE=$TOOOBA_ROOT/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim/exe_HW_sim_baseline

# 2) PICASSO (coloured capabilities): the published colored-toooba commit and
# its colored-cheri-cap-lib submodule (fetched explicitly: the fork's
# .gitmodules points at a private GitLab URL).
RUN cd $TOOOBA_ROOT && git checkout -q -f 912bd0a98eb09150b1cee72fbff15732102c09dd && \
    cd $TOOOBA_ROOT/libs/cheri-cap-lib && \
    git fetch -q https://github.com/coloredcapabilities/colored-cheri-cap-lib.git 4efb9c8879838d630acab646b20996e20dcaf8e0 && \
    git checkout -q FETCH_HEAD
# (git checkout -f dropped the Python 3.8 fix above; reapply it.)
RUN sed -i 's/if len (argv \[j:\]) != 0 and isdecimal (argv \[j\]):/if len (argv [j:]) != 0 and argv[j].isdecimal():/; s/if len(argv\[j:\]) != 0 and isdecimal (argv\[j\]):/if len(argv[j:]) != 0 and argv[j].isdecimal():/' \
    $TOOOBA_ROOT/Tests/Run_regression.py $TOOOBA_ROOT/Tests/Run_benchmarks.py 2>/dev/null || true
# The package dependency list (.depends.mk) is only regenerated when the HPM
# generator inputs change, so it must be removed after patching the RTL or new
# packages (e.g. TeeCam) are never compiled.
RUN sed -i 's/Bool verbose = True;/Bool verbose = False;/' \
        ../../src_Core/RISCY_OOO/procs/RV64G_OOO/MemExePipeline.bsv \
        ../../src_Core/RISCY_OOO/procs/lib/DTlb.bsv \
        ../../src_Core/RISCY_OOO/procs/lib/SplitLSQ.bsv && \
    rm -f .depends.mk && rm -rf build_dir/* && \
    make compile && make simulator && \
    cp exe_HW_sim exe_HW_sim_picasso && cp exe_HW_sim.so exe_HW_sim_picasso.so
ENV SIM_PICASSO=$TOOOBA_ROOT/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim/exe_HW_sim_picasso

# 3) PRISM (HAM, hue-sealed cinvoke/texit, HMM CSRs) on top of PICASSO.
# The patches are copied in here, at their first use, so that editing a patch
# does not invalidate the bsc / baseline / PICASSO layers above.
COPY --chown=$USERNAME:$USERNAME ./patches /home/$USERNAME/patches
RUN cd $TOOOBA_ROOT && git apply /home/$USERNAME/patches/toooba_prism.patch
RUN sed -i 's/Bool verbose = True;/Bool verbose = False;/' \
        ../../src_Core/RISCY_OOO/procs/RV64G_OOO/MemExePipeline.bsv \
        ../../src_Core/RISCY_OOO/procs/lib/DTlb.bsv \
        ../../src_Core/RISCY_OOO/procs/lib/SplitLSQ.bsv && \
    rm -f .depends.mk && rm -rf build_dir/* && \
    make compile && make simulator && \
    cp exe_HW_sim exe_HW_sim_prism && cp exe_HW_sim.so exe_HW_sim_prism.so
ENV SIM_PRISM=$TOOOBA_ROOT/builds/RV64ACDFIMSUxCHERI_Toooba_bluesim/exe_HW_sim_prism
RUN make -C $TOOOBA_ROOT/Tests/elf_to_hex


# ---------------------------------------------------------------------------
# Part 2: QEMU software stack (README.md). Same steps as Dockerfile.qemu.
# ---------------------------------------------------------------------------
USER root
# clang as host compiler: gcc 9/12 on focal miscompile CHERI-QEMU's capability
# emulation (spurious SIGPROT on /sbin/init at boot); clang works.
RUN wget -qO- https://apt.llvm.org/llvm-snapshot.gpg.key | apt-key add - && \
    add-apt-repository -y "deb http://apt.llvm.org/focal/ llvm-toolchain-focal-18 main" && \
    apt-get update && apt-get install -y clang-18 lld-18 && rm -rf /var/lib/apt/lists/* && \
    update-alternatives --install /usr/bin/cc  cc  /usr/bin/clang-18   100 && \
    update-alternatives --install /usr/bin/c++ c++ /usr/bin/clang++-18 100 && \
    update-alternatives --install /usr/bin/gcc gcc /usr/bin/clang-18   100 && \
    update-alternatives --install /usr/bin/g++ g++ /usr/bin/clang++-18 100

USER $USERNAME
WORKDIR /home/$USERNAME

# Source tree layout expected by cheribuild.
ENV CHERI_ROOT=/home/$USERNAME/cheri
RUN mkdir -p $CHERI_ROOT
WORKDIR $CHERI_ROOT

# Throwaway SSH key baked into the disk image (cheribuild extra-files overlay)
# so the guest accepts non-interactive ssh from the scripts in utils_script/.
RUN ssh-keygen -t ed25519 -N "" -f $HOME/.ssh/id_ed25519 && \
    mkdir -p extra-files/root/.ssh && \
    cp $HOME/.ssh/id_ed25519.pub extra-files/root/.ssh/authorized_keys && \
    chmod 700 extra-files/root extra-files/root/.ssh && \
    chmod 600 extra-files/root/.ssh/authorized_keys

# cheribuild (build orchestrator)
RUN git init -q cheribuild && cd cheribuild && \
    git remote add origin https://github.com/CTSRD-CHERI/cheribuild.git && \
    git fetch -q --depth 1 origin d81c47ad751519c0b9ef27c092bc04002aeabd5f && \
    git checkout -q FETCH_HEAD && \
    git apply /home/$USERNAME/patches/cheribuild_prism.patch && \
    sed -i 's/free_blocks = "2g"/free_blocks = "512m"/' pycheribuild/projects/disk_image.py
# The sed shrinks the disk image's free space from 2 GB to 512 MB (the
# experiments write a few hundred MB at most): makefs writes the image sparse,
# but a Docker layer stores the holes as zeros, so the free space costs real
# image size (7.4 GB vs 5.6 GB for the same rootfs).

# QEMU: PICASSO's CHERI-RISC-V QEMU (coloured capabilities) plus the PRISM
# patch: Hue-Addressed Memory (HAM) model, hue-sealed cinvoke/texit, EPVT
# temporal check, mapping-rigidity check and the HMM CSRs.
RUN git init -q qemu && cd qemu && \
    git remote add origin https://github.com/coloredcapabilities/colored-qemu.git && \
    git fetch -q --depth 1 origin 9bfc11d570ee1d163c1645e4f5c1ce8b79710dc4 && \
    git checkout -q FETCH_HEAD && \
    git apply /home/$USERNAME/patches/qemu_prism.patch

# LLVM: PICASSO's CHERI LLVM (coloured-capability builtins) plus the PRISM
# builtins (hue/otype helpers).
RUN git init -q llvm-project && cd llvm-project && \
    git remote add origin https://github.com/coloredcapabilities/colored-llvm.git && \
    git fetch -q --depth 1 origin bc75f185e0fb3b33e9052d58ea2f3cebca149ecc && \
    git checkout -q FETCH_HEAD && \
    git apply /home/$USERNAME/patches/llvm_prism.patch

# CheriBSD: PICASSO's CheriBSD (coloured capabilities, revocation, the MRS
# allocator with its bitmap otype allocator) plus the PRISM patch: /dev/tee
# driver, TEE ioctls, TEE-aware otype range in MRS.
RUN git init -q cheribsd && cd cheribsd && \
    git remote add origin https://github.com/coloredcapabilities/colored-cheribsd.git && \
    git fetch -q --depth 1 origin 7293ce9763c41e179c70d749c73e0ca105224319 && \
    git checkout -q FETCH_HEAD && \
    git apply /home/$USERNAME/patches/cheribsd_prism.patch

# BBL (riscv-pk): the PRISM Hue Management Monitor (HMM): enclave create /
# measure / seal / destroy, HAM programming, interrupt and fault interposition,
# SHA-256 measurement and Ed25519 attestation (HACL*).
RUN git init -q bbl && cd bbl && \
    git remote add origin https://github.com/CTSRD-CHERI/riscv-pk.git && \
    git fetch -q --depth 1 origin 0cb596cf6e49c0014256300b614c5cd30cb90d57 && \
    git checkout -q FETCH_HEAD && \
    git apply /home/$USERNAME/patches/bbl_prism.patch

# Build LLVM/SDK, CheriBSD world + kernel, QEMU, the PRISM firmware and gdb;
# the disk image is made last, once, after everything that lands in the rootfs
# is installed. --skip-update keeps the pinned checkouts above. Each step
# deletes in the same RUN the object directories nothing reads after install,
# so they never reach a layer: the LLVM build tree (the SDK is installed under
# output/sdk), the CheriBSD world objects (the kernel object directory and the
# bootstrap tools in tmp/ stay: `./cheribuild.py cheribsd-riscv64-purecap
# --skip-world --skip-update` still rebuilds the kernel in the container, and
# tmp/legacy/bin/makefs is what the disk-image step runs), the QEMU and gdb
# build trees. Only the first step asks for dependencies (-d); the later ones
# would otherwise re-run installworld and re-install the SDK into their own
# layers, which doubled the image size.
RUN cd $CHERI_ROOT/cheribuild && \
    ./cheribuild.py cheribsd-riscv64-purecap -d --skip-update && \
    rm -rf $CHERI_ROOT/build/llvm-project-build && \
    cd $CHERI_ROOT/build/cheribsd-riscv64-purecap-build/home/$USERNAME/cheri/cheribsd/riscv.riscv64c && \
    find . -mindepth 1 -maxdepth 1 ! -name sys ! -name tmp -exec rm -rf {} + && \
    rm -rf sys/CHERI-QEMU
# CHERI-QEMU with the PRISM model (installed into output/sdk/bin).
RUN cd $CHERI_ROOT/cheribuild && \
    ./cheribuild.py qemu --skip-update && \
    rm -rf $CHERI_ROOT/build/qemu-build
RUN cd $CHERI_ROOT/cheribuild && \
    ./cheribuild.py bbl-baremetal-riscv64-purecap --skip-update
# GDB for the guest (pinned before cheri-14 HEAD required C++17 features our
# clang lacks). Cloned, built and installed into the rootfs in one step so the
# source and build trees (1.1 GB) can be deleted without surviving in a layer.
RUN git init -q gdb && cd gdb && \
    git remote add origin https://github.com/CTSRD-CHERI/gdb.git && \
    git fetch -q --depth 1 origin 6b6284a9a2bbbe50548b7d1271e6984c26b12c24 && \
    git checkout -q FETCH_HEAD && \
    sed -i 's/errors=`(${CC} -c conftest.adb) 2>&1 || echo failure`/errors="failure"/' configure && \
    cd $CHERI_ROOT/cheribuild && \
    ./cheribuild.py gmp-riscv64-hybrid-for-purecap-rootfs mpfr-riscv64-hybrid-for-purecap-rootfs \
                    gdb-riscv64-hybrid-for-purecap-rootfs --skip-update && \
    rm -rf $CHERI_ROOT/build/gdb-* $CHERI_ROOT/build/libgmp-* $CHERI_ROOT/build/mpfr-* \
           $CHERI_ROOT/gdb $CHERI_ROOT/libgmp $CHERI_ROOT/mpfr
# Bootable purecap CheriBSD image (kernel with /dev/tee, gdb, the ssh key from
# extra-files). Written once, here, so no later layer carries a second copy.
RUN cd $CHERI_ROOT/cheribuild && \
    ./cheribuild.py disk-image-riscv64-purecap --skip-update

# Juliet test suite (CWE-416 use-after-free): the fork used by PICASSO and PRISM.
# Only that CWE directory and testcasesupport/ are used; the other 117 CWEs are
# dropped.
RUN git clone https://github.com/coloredcapabilities/juliet-test-suite.git juliet-test-suite-c && \
    cd juliet-test-suite-c && git checkout bfcb081d846ddc6ccf0e1486e1f09cc00a9834a5 && \
    cd testcases && find . -mindepth 1 -maxdepth 1 -type d ! -name 'CWE416_*' -exec rm -rf {} +

# SGX-compatible runtime (trusted + untrusted), EDL generator, example enclaves.
COPY --chown=$USERNAME:$USERNAME ./sgx-compat $CHERI_ROOT/cheritee/sgx-compat
ENV SGX_COMPAT=$CHERI_ROOT/cheritee/sgx-compat
ENV JULIET_TC=$CHERI_ROOT/juliet-test-suite-c/testcases
ENV JULIET_SUP=$CHERI_ROOT/juliet-test-suite-c/testcasesupport
RUN make -C $SGX_COMPAT/trts && \
    for e in faulttest isolation_test stress_test hmm_abuse_test attest_test lifecycle_test churn_test host_abuse_test pvt_fuzz_test regleak_test pvt_test CryptoEnclave sgx-kmeans SGX_SQLite; do make -C $SGX_COMPAT/examples/$e; done && \
    cd $SGX_COMPAT/examples/juliet && JULIET_TC=$JULIET_TC JULIET_SUP=$JULIET_SUP ./build_juliet.sh && \
    test -s juliet_enclave.so && test -s juliet_app

# Artifact scripts, tests and datasets last so editing them keeps the build cache.
COPY --chown=$USERNAME:$USERNAME ./utils_script $CHERI_ROOT/utils_script
COPY --chown=$USERNAME:$USERNAME ./dataset      $CHERI_ROOT/dataset
RUN chmod +x $CHERI_ROOT/utils_script/*.sh $CHERI_ROOT/utils_script/*/*.sh
# Same locations as in the Bluesim image, so Bluespec_simulation.md applies unchanged.
COPY --chown=$USERNAME:$USERNAME ./utils_script/mibench   /home/$USERNAME/bench
COPY --chown=$USERNAME:$USERNAME ./rtl_tests              /home/$USERNAME/rtl_tests
COPY --chown=$USERNAME:$USERNAME ./utils_script/rtl_tests /home/$USERNAME/rtl
RUN chmod +x /home/$USERNAME/rtl/*.sh /home/$USERNAME/bench/*.sh /home/$USERNAME/bench/*.py

ENV SSH_PORT=10003
WORKDIR $CHERI_ROOT
CMD ["/bin/bash"]
