#include "new_window_requested_args.h"
#include "../utils/log.h"

namespace flutter_inappwebview_plugin
{
  NewWindowRequestedArgs::NewWindowRequestedArgs(wil::com_ptr<ICoreWebView2NewWindowRequestedEventArgs> args,
    wil::com_ptr<ICoreWebView2Deferral> deferral)
    : args(args), deferral(deferral),
    completion_([args = std::move(args), deferral = std::move(deferral)](ICoreWebView2* newWindow) {
      if (newWindow) {
        failedLog(args->put_NewWindow(newWindow));
      }
      failedLog(args->put_Handled(TRUE));
      failedLog(deferral->Complete());
    })
  {}

  bool NewWindowRequestedArgs::complete(ICoreWebView2* newWindow)
  {
    return completion_.invoke(newWindow);
  }
}
