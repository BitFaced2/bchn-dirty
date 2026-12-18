package=native_mac_alias
$(package)_version=2.0.7
$(package)_download_path=https://github.com/al45tair/mac_alias/archive/
$(package)_file_name=v$($(package)_version).tar.gz
$(package)_sha256_hash=6f606d3b6bccd2112aeabf1a063f5b5ece87005a5d7e97c8faca23b916e88838
$(package)_install_libdir=$(build_prefix)/lib/python3/dist-packages
# Apple Silicon Macs have no statfs$INODE64; the patch is mac_alias commit
# 2f96a9b897, which falls back to statfs.
$(package)_patches=statfs_arm64.patch

define $(package)_preprocess_cmds
    patch -p1 < $($(package)_patch_dir)/statfs_arm64.patch
endef

define $(package)_build_cmds
    python3 setup.py build
endef

define $(package)_stage_cmds
    mkdir -p $($(package)_install_libdir) && \
    python3 setup.py install --root=$($(package)_staging_dir) --prefix=$(build_prefix) --install-lib=$($(package)_install_libdir)
endef
