// Stub: iommu (QA flags) non usato da PS Play; evita la dipendenza da mdbg.
#include "kernel_iommu.h"

int kernel_iommu_copyin(const void *uaddr, unsigned long kaddr, unsigned long len)
{
    (void)uaddr;
    (void)kaddr;
    (void)len;
    return -1;
}
