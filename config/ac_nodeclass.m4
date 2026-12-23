##*****************************************************************************
## $Id$
##*****************************************************************************
#  AUTHOR:
#    Chris Maestas
#
#  SYNOPSIS:
#    AC_NODECLASS
#
#  DESCRIPTION:
#    Checks for whether to include the "nodeclass" module. By default,
#    this module is included if GPFS is installed.
#
#  WARNINGS:
#    This macro must be placed after AC_PROG_CC or equivalent.
##*****************************************************************************

AC_DEFUN([AC_NODECLASS],
[
  #
  # Check for whether to include the nodeclass module
  #
  AC_CHECK_PROG([ac_have_gpfs], [mmlsnodeclass], [yes], [no],
                [$PATH:/usr/lpp/mmfs/bin])
  AC_MSG_CHECKING([for whether to build nodeclass module])
  AC_ARG_WITH([nodeclass],
    AS_HELP_STRING([--with-nodeclass],[Build nodeclass module for GPFS node classes]),
    [ case "$withval" in
        no)  ac_with_nodeclass=no ;;
        yes) ac_with_nodeclass=yes ;;
        *)   AC_MSG_RESULT([doh!])
             AC_MSG_ERROR([bad value "$withval" for --with-nodeclass]) ;;
      esac
    ]
  )
  AC_MSG_RESULT([${ac_with_nodeclass=$ac_have_gpfs}])

  if test "$ac_with_nodeclass" = "yes"; then
      AC_ADD_STATIC_MODULE("nodeclass")
  fi
])
