# Environment Setup

<!-- md-trans-meta sourceCommit=9c21ba612fe0a349a6578aed7d4b0626e8e36cdf translatedAt=2026-12-22T07:27:26.243Z pushedAt=2026-12-23T09:31:28.283Z nl=2 -->

- Before developing an Ascend C general-purpose operator, install the **driver firmware** and **CANN software package**. For details, see [CANN Quick Installation](https://www.hiascend.com/cann/download) to complete the environment preparation.

    > [!NOTE] Note
    > After installing the CANN software package, when the CANN running user compiles and runs, log in to the environment as the CANN running user and run the `source ${INSTALL_DIR}/set_env.sh` command to set environment variables. Replace `${INSTALL_DIR}` with the storage path of the installed CANN files. For example, if the installation is performed as the root user, the default storage path is **/usr/local/Ascend/cann**.

- Install CMake. When compiling an Ascend C general-purpose operator with CMake, CMake 3.16 or later is required. If the version does not meet the requirement, refer to the following example to install a version that meets the requirement.

  Example: Install CMake 3.16.0 (x86\_64 architecture).

  ```bash
  mkdir -p cmake-3.16 && wget -qO- "https://cmake.org/files/v3.16/cmake-3.16.0-Linux-x86_64.tar.gz" | tar --strip-components=1 -xz -C cmake-3.16
  export PATH=`pwd`/cmake-3.16/bin:$PATH
  ```
