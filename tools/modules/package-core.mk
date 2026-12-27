# Portable package manifest, lock, resolution and initialization inventory.
ZOV_PACKAGE_CORE_OBJS = pkg/init.o pkg/manifest.o pkg/lock.o pkg/resolver.o
ZOV_PACKAGE_CORE_HEADERS = include/common.h include/diag.h include/platform.h \
       include/zov_version.h \
       pkg/pkg.h pkg/init.h pkg/archive.h pkg/gzip.h pkg/tar_internal.h \
       pkg/admin.h pkg/init_add.h pkg/project_cli.h pkg/build_run_cli.h \
       lib/std/zov_compat.h
