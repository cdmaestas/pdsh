##*****************************************************************************
## $Id$
##*****************************************************************************
#  AUTHOR:
#    Chris Maestas
#
#  SYNOPSIS:
#    AC_REACHABLE
#
#  DESCRIPTION:
#    Checks for whether to include the "reachable" module. By default,
#    this module is included, but may be disabled by passing
#    --without-reachable to the configure script.
#
#  WARNINGS:
#    This macro must be placed after AC_PROG_CC or equivalent.
##*****************************************************************************

AC_DEFUN([AC_REACHABLE],
[
  #
  # Check for whether to include the reachable module
  #
  AC_MSG_CHECKING([for whether to build reachable module])
  AC_ARG_WITH([reachable],
    AS_HELP_STRING([--without-reachable],[Do not include the reachable module]),
    [ case "$withval" in
        no)  ac_with_reachable=no ;;
        yes) ac_with_reachable=yes ;;
        *)   AC_MSG_RESULT([doh!])
             AC_MSG_ERROR([bad value "$withval" for --with-reachable]) ;;
      esac
    ]
  )
  AC_MSG_RESULT([${ac_with_reachable=yes}])

  if test "$ac_with_reachable" = "yes"; then
      AC_ADD_STATIC_MODULE("reachable")
  fi
])
