# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: MIT
def adapt(source):
    marker='// NW_COLLECTION_MODAL_ROUTING'
    if marker in source:
        return source.replace('if nwCollectionVisible{return false}\n        menuPresentationActive','if nwCollectionVisible{return false}\n        return menuPresentationActive')
    source=source.replace('.merge(with:NotificationCenter.default.publisher(for:Notification.Name("NWCollectionVisibilityChanged")))','')
    state='@State private var nwPSPVisible=false'
    assert state in source
    source=source.replace(state,state+'\n    @State private var nwCollectionVisible=false\n    '+marker,1)
    source=source.replace('private var mainAudioInterfaceActive: Bool {','private var mainAudioInterfaceActive: Bool {\n        if nwCollectionVisible{return false}',1)
    source=source.replace('if nwCollectionVisible{return false}\n        menuPresentationActive','if nwCollectionVisible{return false}\n        return menuPresentationActive',1)
    branch='if menuPresentationActive || appState.gameplayLaunchTransition != nil {'
    assert branch in source
    source=source.replace(branch,'if !nwCollectionVisible && (menuPresentationActive || appState.gameplayLaunchTransition != nil) {',1)
    handler='''        .onReceive(NotificationCenter.default.publisher(for:Notification.Name("NWCollectionVisibilityChanged"))){event in
            nwCollectionVisible=(event.object as? NSNumber)?.boolValue ?? false
            if nwCollectionVisible{menuControllerInput.stop()}else{menuControllerInput.start();menuControllerInput.setMenuActive(menuScreenActive)}
        }
'''
    anchor='        .onChange(of: menuScreenActive) { _, active in'
    assert anchor in source;source=source.replace(anchor,handler+anchor,1)
    source=source.replace('menuControllerInput.start()','if !nwCollectionVisible{menuControllerInput.start()}')
    source=source.replace('menuControllerInput.setMenuActive(menuScreenActive)','menuControllerInput.setMenuActive(menuScreenActive && !nwCollectionVisible)')
    source=source.replace('menuControllerInput.setMenuActive(active)','menuControllerInput.setMenuActive(active && !nwCollectionVisible)')
    return source
