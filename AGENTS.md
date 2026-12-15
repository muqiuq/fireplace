# Fireplace versioning

Increment only the patch number in `VERSION` once per change set, before building or packaging. Keep the major and minor numbers unchanged. A rebuild of the same changes keeps the same version. The pre-commit hook recognizes a patch bump that is already staged.
