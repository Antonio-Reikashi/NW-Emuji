#if defined(NW_WAYFINDER_PRESENTATION)
#include "NWPSPPresentationPolicy.h"
#endif
// SPDX-License-Identifier: GPL-2.0-or-later
#import "NWOpenStudy.h"
#import <objc/message.h>
#import <Vision/Vision.h>
#import <GameController/GameController.h>
#import <SafariServices/SafariServices.h>
#import "ARMSX2iOS-Swift.h"

static NSURL *NWDocuments(void){
    NSURL *support=[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder=[support URLByAppendingPathComponent:@"Study" isDirectory:YES];
    [NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];
    return folder;
}
#if defined(NW_PLAYER_DEV_STUDY_SERVICE)
static NSDictionary *NWServiceConfig(void){
    if([NSProcessInfo.processInfo.arguments containsObject:@"--uitesting-offline-wayfinder"])return @{@"url":@"http://127.0.0.1:9",@"token":@"offline-test"};
    return [NSDictionary dictionaryWithContentsOfURL:[NWDocuments() URLByAppendingPathComponent:@"WayfinderServices.plist"]] ?: @{};
}
static NSString *NWServiceError(NSError *error,NSInteger status,BOOL valid){
    if(error){
        if(error.code==NSURLErrorTimedOut)return @"Wayfinder non ha risposto in tempo. Puoi riprovare o riprendere il gioco.";
        if(error.code==NSURLErrorCannotFindHost || error.code==NSURLErrorDNSLookupFailed)return @"Non trovo il Mac del servizio Wayfinder. Controlla il collegamento nelle impostazioni e la rete locale.";
        if(error.code==NSURLErrorCannotConnectToHost)return @"Il servizio Wayfinder sul Mac non è avviato o non è raggiungibile. Puoi riprendere il gioco e riprovare.";
        if(error.code==NSURLErrorCancelled)return @"Richiesta Wayfinder annullata.";
        return @"Connessione Wayfinder non disponibile. Controlla l’accesso alla rete locale e il collegamento al servizio.";
    }
    if(status==401 || status==403)return @"Il codice di collegamento Wayfinder non è valido. Controllalo nelle impostazioni del player.";
    return status==200 && valid?nil:@"Il servizio Wayfinder non ha restituito una risposta valida. Puoi riprovare o riprendere il gioco.";
}
static NSURLSessionDataTask *NWDevServiceRequest(NSString *route,NSDictionary *body,void (^done)(NSDictionary *,NSString *)){
    NSDictionary *config=NWServiceConfig();NSString *base=config[@"url"],*token=config[@"token"];
    NSURL *url=base.length?[NSURL URLWithString:[base stringByAppendingString:route]]:nil;
    if(!url || !token.length){done(nil,@"Collega il servizio privato Wayfinder nelle impostazioni del player.");return nil;}
    static NSURLSession *session;static dispatch_once_t once;
    dispatch_once(&once,^{NSURLSessionConfiguration *settings=NSURLSessionConfiguration.ephemeralSessionConfiguration;
        settings.waitsForConnectivity=NO;settings.timeoutIntervalForRequest=8;settings.timeoutIntervalForResource=12;
        session=[NSURLSession sessionWithConfiguration:settings];});
    NSMutableURLRequest *request=[NSMutableURLRequest requestWithURL:url];request.HTTPMethod=@"POST";request.timeoutInterval=8;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    [request setValue:[@"Bearer " stringByAppendingString:token] forHTTPHeaderField:@"Authorization"];
    request.HTTPBody=[NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    __block BOOL completed=NO;
    void (^finish)(NSDictionary *,NSString *)=^(NSDictionary *result,NSString *message){
        dispatch_async(dispatch_get_main_queue(),^{if(completed)return;completed=YES;done(result,message);});
    };
    NSURLSessionDataTask *task=[session dataTaskWithRequest:request completionHandler:^(NSData *data,NSURLResponse *response,NSError *error){
        id json=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
        NSDictionary *result=[json isKindOfClass:NSDictionary.class]?json:nil;
        NSInteger status=[response isKindOfClass:NSHTTPURLResponse.class]?((NSHTTPURLResponse *)response).statusCode:0;
        NSString *message=NWServiceError(error,status,result!=nil);
        finish(status==200 && !error?result:nil,message);
    }];
    __weak NSURLSessionDataTask *weakTask=task;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,12*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        if(completed)return;completed=YES;[weakTask cancel];
        done(nil,@"Wayfinder non ha risposto entro 12 secondi. Riprova oppure riprendi il gioco.");
    });
    [task resume];return task;
}
static void NWDevServiceCheck(void){
    NWDevServiceRequest(@"/v1/study/analyze",@{@"lines":@[@"日本語"],@"language":@"it"},^(NSDictionary *result,NSString *message){
        NSDictionary *report=@{@"reachable":@([result[@"lines"] isKindOfClass:NSArray.class]),@"message":message ?: @"OK",@"checkedAt":@([NSDate date].timeIntervalSince1970)};
        NSData *data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
        [data writeToURL:[NWDocuments() URLByAppendingPathComponent:@"WayfinderConnectivity.json"] options:NSDataWritingAtomic error:nil];
    });
}
static void NWDevServiceSettings(UIViewController *host){
    NSDictionary *current=NWServiceConfig();
    UIAlertController *alert=[UIAlertController alertControllerWithTitle:@"Collega Wayfinder" message:@"Tieni il Mac acceso e l’iPhone sulla stessa rete. I dati attuali sono già compilati: modificali solo per collegarti a un altro servizio Wayfinder." preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *field){field.placeholder=@"Indirizzo del servizio Wayfinder";field.text=current[@"url"];field.keyboardType=UIKeyboardTypeURL;field.autocapitalizationType=UITextAutocapitalizationTypeNone;field.autocorrectionType=UITextAutocorrectionTypeNo;}];
    [alert addTextFieldWithConfigurationHandler:^(UITextField *field){field.placeholder=@"Codice di collegamento";field.secureTextEntry=YES;field.text=current[@"token"];field.autocapitalizationType=UITextAutocapitalizationTypeNone;}];
    [alert addAction:[UIAlertAction actionWithTitle:@"Salva" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action){
        NSString *base=[alert.textFields[0].text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        while([base hasSuffix:@"/"])base=[base substringToIndex:base.length-1];
        NSURL *url=[NSURL URLWithString:base];NSString *token=alert.textFields[1].text;
        if(![@[@"https",@"http"] containsObject:url.scheme] || !url.host.length || !token.length)return;
        NSDictionary *config=@{@"url":base,@"token":token};NSURL *target=[NWDocuments() URLByAppendingPathComponent:@"WayfinderServices.plist"];
        [config writeToURL:target error:nil];[NSFileManager.defaultManager setAttributes:@{NSFileProtectionKey:NSFileProtectionCompleteUntilFirstUserAuthentication} ofItemAtPath:target.path error:nil];
    }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Annulla" style:UIAlertActionStyleCancel handler:nil]];[host presentViewController:alert animated:YES completion:nil];
}
static void NWDevServiceVerify(UIViewController *host){
    __weak UIViewController *weak=host;
    NWDevServiceRequest(@"/v1/study/analyze",@{@"lines":@[@"日本語"],@"language":@"it"},^(NSDictionary *result,NSString *message){
        UIViewController *host=weak;if(!host.view.window || host.presentedViewController)return;
        BOOL ready=[result[@"lines"] isKindOfClass:NSArray.class];
        UIAlertController *alert=[UIAlertController alertControllerWithTitle:ready?@"Wayfinder è collegato":@"Collegamento non disponibile" message:ready?@"Il servizio risponde. Puoi tornare alla partita e studiare con la bussola.":message preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"Va bene" style:UIAlertActionStyleDefault handler:nil]];[host presentViewController:alert animated:YES completion:nil];
    });
}
#endif

static NSURLSessionDataTask *NWRequest(NSString *route,NSDictionary *body,void (^done)(NSDictionary *,NSString *)){
#if defined(NW_PLAYER_DEV_STUDY_SERVICE)
    return NWDevServiceRequest(route,body,done);
#else
    dispatch_async(dispatch_get_main_queue(),^{done(nil,@"Lo studio si apre nella pagina di Nihon-go Wayfinder.");});
    return nil;
#endif
}
void NWOpenServiceCheck(void){}
void NWOpenServiceSettings(UIViewController *host){
    (void)host;
}
void NWOpenServiceVerify(UIViewController *host){
    __weak UIViewController *weak=host;
    NWRequest(@"/v1/study/analyze",@{@"lines":@[@"日本語"],@"language":@"it"},^(NSDictionary *result,NSString *message){
        UIViewController *host=weak;if(!host.view.window || host.presentedViewController)return;
        BOOL ready=[result[@"lines"] isKindOfClass:NSArray.class];
        UIAlertController *alert=[UIAlertController alertControllerWithTitle:ready?@"Studio pronto":@"Studio non disponibile" message:ready?@"Lo studio funziona sul dispositivo. Puoi tornare alla partita e usare la bussola.":message preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"Va bene" style:UIAlertActionStyleDefault handler:nil]];[host presentViewController:alert animated:YES completion:nil];
    });
}
@interface NWOpenStudyController:UIViewController
@property UIImage *snapshot;
@property(copy) void (^resume)(void);
@property UIImageView *imageView;
@property UIView *shade;
@property UIView *card;
@property CAGradientLayer *gradient;
@property UIImageView *compass;
@property UILabel *heading;
@property NWOpenWordDetailsController *details;
@property NSDictionary *selectedItem;
@property NSDictionary *wordResult;
@property NSMutableArray<NSNumber *> *selectionHistory;
@property BOOL restoringSelection;
@property BOOL looking;
@property BOOL saved;
@property NSString *lookupMessage;
@property UIStackView *chips;
@property UIButton *closeButton;
@property UILabel *status;
@property UIButton *retryButton;
@property NSURLSessionDataTask *networkTask;
@property BOOL finished;
@property NSUInteger analysisRevision;
@property NSUInteger automaticRetries;
@property NSMutableArray<UIButton *> *words;
@property NSMutableArray<NSDictionary *> *wordInfo;
@property NSArray<NWOpenOCRLine *> *recognized;
@property NSArray<NSDictionary *> *analyzed;
@property NSString *query;
@property NSUInteger revision;
@property NSString *targetFilter;
@end
@implementation NWOpenStudyController
- (void)viewDidLoad{
    [super viewDidLoad];self.view.backgroundColor=UIColor.blackColor;
    self.targetFilter=[NWOpenControlsController studyTargetFilter];
    self.imageView=[[UIImageView alloc] initWithImage:self.snapshot];self.imageView.contentMode=UIViewContentModeScaleAspectFit;[self.view addSubview:self.imageView];
    self.shade=[UIView new];self.shade.backgroundColor=[UIColor colorWithWhite:0 alpha:0.25];self.shade.userInteractionEnabled=NO;[self.view addSubview:self.shade];
    self.words=[NSMutableArray new];self.wordInfo=[NSMutableArray new];
    self.card=[UIView new];self.card.layer.cornerRadius=25;self.card.clipsToBounds=YES;self.card.hidden=YES;
    self.gradient=[CAGradientLayer layer];self.gradient.colors=@[(id)[UIColor colorWithRed:0.94 green:0.89 blue:0.99 alpha:1].CGColor,(id)[UIColor colorWithRed:0.81 green:0.76 blue:0.94 alpha:1].CGColor];self.gradient.startPoint=CGPointZero;self.gradient.endPoint=CGPointMake(1,1);[self.card.layer addSublayer:self.gradient];[self.view addSubview:self.card];
    self.compass=[[UIImageView alloc] initWithImage:[UIImage imageNamed:@"WayfinderCompass.png"]];self.compass.contentMode=UIViewContentModeScaleAspectFit;[self.card addSubview:self.compass];
    self.heading=[UILabel new];self.heading.accessibilityIdentifier=@"nw.open.heading";self.heading.font=[UIFont fontWithName:@"Georgia" size:27];self.heading.textColor=[UIColor colorWithRed:0.20 green:0.12 blue:0.33 alpha:1];[self.card addSubview:self.heading];
    self.selectionHistory=[NSMutableArray new];
    __weak NWOpenStudyController *weak=self;
    self.details=[NWOpenWordDetailsController make:^(NSString *action,NSDictionary *data){[weak detailAction:action data:data];}];
    [self addChildViewController:self.details];[self.card addSubview:self.details.view];[self.details didMoveToParentViewController:self];
    self.chips=[UIStackView new];self.chips.axis=UILayoutConstraintAxisHorizontal;self.chips.spacing=9;
    UIScrollView *scroll=[UIScrollView new];scroll.tag=77;scroll.showsHorizontalScrollIndicator=NO;[scroll addSubview:self.chips];[self.card addSubview:scroll];
    UIColor *linkColor=[UIColor colorWithRed:0.32 green:0.20 blue:0.47 alpha:1];
    UIButton *full=[UIButton buttonWithType:UIButtonTypeSystem];[full setTitle:@"Apri in Wayfinder" forState:UIControlStateNormal];[full setImage:[UIImage systemImageNamed:@"arrow.up.right"] forState:UIControlStateNormal];full.semanticContentAttribute=UISemanticContentAttributeForceRightToLeft;full.tintColor=linkColor;[full setTitleColor:linkColor forState:UIControlStateNormal];[full addTarget:self action:@selector(openWayfinder) forControlEvents:UIControlEventTouchUpInside];full.titleLabel.font=[UIFont fontWithName:@"Georgia" size:16];full.tag=78;[self.card addSubview:full];
    UIButton *credit=[UIButton buttonWithType:UIButtonTypeSystem];[credit setTitle:@"Dati: JMdict · JMnedict · KANJIDIC2\nEDRDG · CC BY-SA 4.0" forState:UIControlStateNormal];credit.titleLabel.font=[UIFont fontWithName:@"Georgia" size:10];credit.titleLabel.numberOfLines=2;credit.titleLabel.textAlignment=NSTextAlignmentCenter;credit.titleLabel.lineBreakMode=NSLineBreakByWordWrapping;[credit setTitleColor:linkColor forState:UIControlStateNormal];[credit addTarget:self action:@selector(dictionaryLicense) forControlEvents:UIControlEventTouchUpInside];credit.tag=79;[self.card addSubview:credit];
    full.accessibilityIdentifier=@"nw.open.wayfinder";credit.accessibilityIdentifier=@"nw.open.credits";
    self.closeButton=[UIButton buttonWithType:UIButtonTypeSystem];[self.closeButton setTitle:@"Riprendi" forState:UIControlStateNormal];[self.closeButton setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];self.closeButton.backgroundColor=[UIColor colorWithWhite:0.12 alpha:0.9];self.closeButton.layer.cornerRadius=20;[self.closeButton addTarget:self action:@selector(closeStudy) forControlEvents:UIControlEventTouchUpInside];self.closeButton.titleLabel.font=[UIFont fontWithName:@"Georgia" size:16];self.closeButton.accessibilityIdentifier=@"nw.open.resume";[self.view addSubview:self.closeButton];
    self.status=[UILabel new];self.status.text=@"Riconosco il giapponese…";self.status.numberOfLines=3;self.status.font=[UIFont fontWithName:@"Georgia" size:12];self.status.textColor=UIColor.whiteColor;self.status.textAlignment=NSTextAlignmentCenter;[self.view addSubview:self.status];
    self.status.accessibilityIdentifier=@"nw.open.status";
    self.retryButton=[UIButton buttonWithType:UIButtonTypeSystem];[self.retryButton setTitle:@"Riprova" forState:UIControlStateNormal];[self.retryButton setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];self.retryButton.backgroundColor=[UIColor colorWithWhite:0.18 alpha:1];self.retryButton.layer.cornerRadius=18;self.retryButton.titleLabel.font=[UIFont fontWithName:@"Georgia" size:16];self.retryButton.hidden=YES;self.retryButton.accessibilityIdentifier=@"nw.open.retry";[self.retryButton addTarget:self action:@selector(retryAnalysis) forControlEvents:UIControlEventTouchUpInside];[self.view addSubview:self.retryButton];
    self.automaticRetries=1;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(becameActive) name:UIApplicationDidBecomeActiveNotification object:nil];
    [self analyze];
}
- (void)dealloc{[NSNotificationCenter.defaultCenter removeObserver:self];[self.networkTask cancel];}
- (void)becameActive{
    if(!self.finished && !self.retryButton.hidden && self.automaticRetries){self.automaticRetries--;[self retryAnalysis];}
}
- (CGRect)imageRect{
    CGFloat aspect=self.snapshot.size.height>0?self.snapshot.size.width/self.snapshot.size.height:4.0/3.0;
    return NWWayfinderStudyLayout(self.view.bounds.size,self.view.safeAreaInsets,aspect).viewport;
}
- (void)viewDidLayoutSubviews{
    [super viewDidLayoutSubviews];CGRect bounds=self.view.bounds;UIEdgeInsets safe=self.view.safeAreaInsets;BOOL portrait=bounds.size.height>bounds.size.width;
    CGFloat aspect=self.snapshot.size.height>0?self.snapshot.size.width/self.snapshot.size.height:4.0/3.0;
    NWWayfinderStudyGeometry layout=NWWayfinderStudyLayout(bounds.size,safe,aspect);
    CGRect image=[self imageRect];self.imageView.frame=image;self.shade.frame=image;
    self.imageView.accessibilityIdentifier=@"nw.open.study-frame";self.imageView.isAccessibilityElement=YES;self.imageView.accessibilityLabel=@"Fotogramma del gioco";
    self.card.accessibilityIdentifier=@"nw.open.study-card";
    self.card.frame=layout.card;self.gradient.frame=self.card.bounds;
    self.compass.frame=CGRectMake(18,14,54,54);self.heading.frame=CGRectMake(84,16,self.card.bounds.size.width-105,50);
    self.details.view.frame=CGRectMake(0,110,self.card.bounds.size.width,MAX(0,self.card.bounds.size.height-200));
    UIScrollView *scroll=[self.card viewWithTag:77];scroll.frame=CGRectMake(20,74,self.card.bounds.size.width-40,34);self.chips.frame=(CGRect){CGPointZero,[self.chips systemLayoutSizeFittingSize:UILayoutFittingCompressedSize]};scroll.contentSize=self.chips.bounds.size;
    [self.card viewWithTag:78].frame=CGRectMake(20,self.card.bounds.size.height-50,self.card.bounds.size.width-40,40);
    [self.card viewWithTag:79].frame=CGRectMake(12,self.card.bounds.size.height-86,self.card.bounds.size.width-24,32);
    [self.closeButton setTitle:portrait?@"Riprendi":nil forState:UIControlStateNormal];[self.closeButton setImage:portrait?nil:[UIImage systemImageNamed:@"play.fill"] forState:UIControlStateNormal];self.closeButton.tintColor=UIColor.whiteColor;self.closeButton.accessibilityLabel=@"Riprendi il gioco";
    self.closeButton.frame=layout.resume;self.status.frame=layout.status;
    [self.retryButton setTitle:portrait?@"Riprova":nil forState:UIControlStateNormal];[self.retryButton setImage:portrait?nil:[UIImage systemImageNamed:@"arrow.clockwise"] forState:UIControlStateNormal];self.retryButton.tintColor=UIColor.whiteColor;self.retryButton.accessibilityLabel=@"Riprova";self.retryButton.frame=layout.retry;
    [self.view bringSubviewToFront:self.retryButton];[self.view bringSubviewToFront:self.closeButton];
    for(NSUInteger i=0;i<self.words.count;i++){
        CGRect normalized=[self.wordInfo[i][@"rect"] CGRectValue];
        self.words[i].frame=CGRectInset(CGRectMake(image.origin.x+normalized.origin.x*image.size.width,image.origin.y+normalized.origin.y*image.size.height,normalized.size.width*image.size.width,normalized.size.height*image.size.height),-3,-3);
    }
}
- (void)analyze{
    UIImage *image=self.snapshot;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSError *error=nil;NSArray<NWOpenOCRLine *> *candidates=[NWOpenOCR recognize:image error:&error];
        dispatch_async(dispatch_get_main_queue(),^{
            if(self.finished)return;
            self.recognized=candidates;
            if(error || !candidates.count){self.status.text=@"Nessun testo leggibile in questo fotogramma.";return;}
            [self retryAnalysis];
        });
    });
}
- (void)retryAnalysis{
    if(self.finished || !self.recognized.count)return;
    NSUInteger revision=++self.analysisRevision;[self.networkTask cancel];self.retryButton.hidden=YES;
    self.status.text=@"Collego Wayfinder… puoi sempre premere Riprendi.";
    NSArray *lines=[self.recognized valueForKey:@"string"];
    NSArray *alternatives=[self.recognized valueForKey:@"alternatives"];
    NSArray *consensus=[self.recognized valueForKey:@"consensusAlternatives"];
    __weak NWOpenStudyController *weak=self;
    self.networkTask=NWRequest(@"/v1/study/analyze",@{@"lines":lines,@"lineAlternatives":alternatives,@"lineConsensusAlternatives":consensus,@"language":@"it",@"targetFilter":self.targetFilter},^(NSDictionary *response,NSString *message){
        NWOpenStudyController *self=weak;if(!self || self.finished || revision!=self.analysisRevision)return;
        self.networkTask=nil;
        if(![response[@"lines"] isKindOfClass:NSArray.class]){
            self.status.text=message ?: @"Risposta Wayfinder non valida.";self.retryButton.hidden=NO;
            return;
        }
        self.analyzed=response[@"lines"];[self showWords];self.status.text=self.words.count?@"Tocca una parola per studiarla.":[self.targetFilter isEqualToString:@"unfiltered"]?@"Nessun testo leggibile in questo fotogramma.":@"Nessun testo giapponese leggibile in questo fotogramma. Puoi riprendere il gioco e riprovare.";
    });
}
- (void)showWords{
    NSArray<UIColor *> *colors=@[[UIColor colorWithRed:0.78 green:0.67 blue:1 alpha:1],[UIColor colorWithRed:0.53 green:0.86 blue:0.88 alpha:1],[UIColor colorWithRed:0.86 green:0.65 blue:0.85 alpha:1],[UIColor colorWithRed:0.62 green:0.76 blue:1 alpha:1]];
    for(NSUInteger line=0;line<MIN(self.analyzed.count,self.recognized.count);line++){
        NWOpenOCRLine *candidate=self.recognized[line];NSDictionary *analysis=self.analyzed[line];
        NSString *text=analysis[@"text"] ?: candidate.string;NSArray *tokens=analysis[@"tokens"];
        NSMutableArray *ranges=[NSMutableArray new];
        for(NSDictionary *token in tokens)[ranges addObject:[NSValue valueWithRange:NSMakeRange([token[@"start"] unsignedIntegerValue],[token[@"length"] unsignedIntegerValue])]];
        NSArray *rectangles=[candidate rectanglesForRanges:ranges text:text];
        for(NSUInteger index=0;index<tokens.count;index++){
            NSDictionary *token=tokens[index];
            if(![NWOpenControlsController allowsStudyTarget:token[@"surface"] filter:self.targetFilter])continue;
            NSRange range=[ranges[index] rangeValue];if(NSMaxRange(range)>text.length || !range.length)continue;
            if(index>=rectangles.count || ![rectangles[index] isKindOfClass:NSValue.class])continue;CGRect r=[rectangles[index] CGRectValue];
            UIButton *button=[UIButton buttonWithType:UIButtonTypeCustom];UIColor *color=colors[self.words.count%colors.count];button.backgroundColor=[color colorWithAlphaComponent:0.18];button.layer.borderColor=[color colorWithAlphaComponent:0.9].CGColor;button.layer.borderWidth=1.2;button.layer.cornerRadius=6;button.layer.shadowColor=color.CGColor;button.layer.shadowOpacity=0.9;button.layer.shadowRadius=7;button.layer.shadowOffset=CGSizeZero;button.accessibilityLabel=token[@"surface"];button.accessibilityIdentifier=[@"nw.open.word." stringByAppendingString:token[@"surface"]];
            button.tag=self.words.count;[button addTarget:self action:@selector(selectWord:) forControlEvents:UIControlEventTouchUpInside];
            [self.words addObject:button];[self.wordInfo addObject:@{@"token":token,@"line":@(line),@"rect":[NSValue valueWithCGRect:r]}];[self.view insertSubview:button belowSubview:self.card];
        }
    }
    [self.view setNeedsLayout];
}
- (void)selectWord:(UIButton *)button{
    NSDictionary *item=self.wordInfo[button.tag];NSDictionary *token=item[@"token"];
    self.query=token[@"dictionaryForm"]==NSNull.null?token[@"surface"]:(token[@"dictionaryForm"] ?: token[@"surface"]);
    if(!self.restoringSelection && ![self.selectionHistory.lastObject isEqual:@(button.tag)])[self.selectionHistory addObject:@(button.tag)];
    self.selectedItem=item;self.wordResult=nil;self.looking=YES;self.saved=NO;self.lookupMessage=nil;
    self.heading.text=token[@"surface"];self.status.hidden=YES;[self updateDetails];NSUInteger revision=++self.revision;
    for(UIView *chip in self.chips.arrangedSubviews){[self.chips removeArrangedSubview:chip];[chip removeFromSuperview];}
    NSArray *tokens=self.analyzed[[item[@"line"] unsignedIntegerValue]][@"tokens"];
    for(NSDictionary *neighbor in tokens){
        UIButton *chip=[UIButton buttonWithType:UIButtonTypeSystem];[chip setTitle:neighbor[@"surface"] forState:UIControlStateNormal];chip.titleLabel.font=[UIFont fontWithName:@"Georgia" size:16];chip.accessibilityIdentifier=[@"nw.open.token." stringByAppendingString:neighbor[@"surface"]];
        BOOL selected=[neighbor[@"start"] isEqual:token[@"start"]];chip.accessibilityValue=selected?@"Selezionata":@"Non selezionata";
        UIButtonConfiguration *style=UIButtonConfiguration.plainButtonConfiguration;style.baseForegroundColor=[UIColor colorWithRed:0.30 green:0.19 blue:0.43 alpha:1];style.background.backgroundColor=[UIColor colorWithRed:0.80 green:0.72 blue:0.94 alpha:selected?0.8:0.3];style.background.cornerRadius=10;style.contentInsets=NSDirectionalEdgeInsetsMake(5,10,5,10);chip.configuration=style;
        NSUInteger index=[self.wordInfo indexOfObjectPassingTest:^BOOL(NSDictionary *info,NSUInteger index,BOOL *stop){return [info[@"line"] isEqual:item[@"line"]] && [info[@"token"] isEqual:neighbor];}];
        if(index==NSNotFound)continue;chip.tag=index;[chip addTarget:self action:@selector(selectWord:) forControlEvents:UIControlEventTouchUpInside];[self.chips addArrangedSubview:chip];
    }
    if(self.card.hidden){
        self.card.hidden=NO;self.card.alpha=0;self.card.transform=CGAffineTransformMakeScale(0.92,0.92);
        [UIView transitionWithView:self.compass duration:0.25 options:UIViewAnimationOptionTransitionFlipFromLeft animations:^{} completion:^(BOOL finished){[UIView animateWithDuration:0.25 animations:^{self.card.alpha=1;self.card.transform=CGAffineTransformIdentity;}];}];
    }
    [self.view setNeedsLayout];
    [self.networkTask cancel];
    NSMutableDictionary *query=[@{@"text":self.query,@"surface":token[@"surface"],@"language":@"it"} mutableCopy];
    if([token[@"entryId"] isKindOfClass:NSNumber.class])query[@"entryId"]=token[@"entryId"];
    self.networkTask=NWRequest(@"/v1/dictionary/search",query,^(NSDictionary *response,NSString *message){
        if(self.finished || revision!=self.revision)return;
        self.wordResult=response;self.looking=NO;self.lookupMessage=message;
        if(!message && ![response[@"entries"] count])self.lookupMessage=@"Nessuna voce univoca: potrebbe essere un nome proprio o un testo da correggere.";
        [self updateDetails];
    });
}
- (void)updateDetails{
    NSDictionary *item=self.selectedItem;if(!item)return;
    NSDictionary *token=item[@"token"],*line=self.analyzed[[item[@"line"] unsignedIntegerValue]];
    NSUInteger start=[token[@"start"] unsignedIntegerValue],end=start+[token[@"length"] unsignedIntegerValue];
    NSMutableArray *grammar=[NSMutableArray new];
    for(NSDictionary *match in line[@"grammar"]){
        for(NSDictionary *span in match[@"spans"]){if([span[@"start"] unsignedIntegerValue]<end && [span[@"end"] unsignedIntegerValue]>start){[grammar addObject:match];break;}}
    }
    [self.details update:@{@"token":token,@"entries":self.wordResult[@"entries"] ?: @[],@"kanji":self.wordResult[@"kanji"] ?: @[],@"grammar":grammar,@"sentence":line[@"text"] ?: @"",@"loading":@(self.looking),@"message":self.lookupMessage ?: @"",@"canGoBack":@(self.selectionHistory.count>1),@"saved":@(self.saved)}];
}
- (void)detailAction:(NSString *)action data:(NSDictionary *)data{
    if([action isEqualToString:@"previous"]){
        if(self.selectionHistory.count<2)return;[self.selectionHistory removeLastObject];self.restoringSelection=YES;[self selectWord:self.words[self.selectionHistory.lastObject.unsignedIntegerValue]];self.restoringSelection=NO;return;
    }
    if([action isEqualToString:@"reading"]){
        if(!self.selectedItem)return;
        NSMutableDictionary *token=[self.selectedItem[@"token"] mutableCopy];
        for(NSString *key in @[@"entryId",@"dictionaryForm",@"formText",@"compoundText"]){if(data[key])token[key]=data[key];}
        NSMutableDictionary *item=[self.selectedItem mutableCopy];item[@"token"]=token;
        NSUInteger index=self.selectionHistory.lastObject.unsignedIntegerValue;self.wordInfo[index]=item;
        self.restoringSelection=YES;[self selectWord:self.words[index]];self.restoringSelection=NO;return;
    }
    if([action isEqualToString:@"save"]){
        NSURL *folder=[NWDocuments() URLByAppendingPathComponent:@"WayfinderStudy" isDirectory:YES];[NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];
        NSURL *url=[folder URLByAppendingPathComponent:@"phrases.json"];NSData *existing=[NSData dataWithContentsOfURL:url];id decoded=existing?[NSJSONSerialization JSONObjectWithData:existing options:NSJSONReadingMutableContainers error:nil]:nil;
        NSMutableArray *phrases=[decoded isKindOfClass:NSMutableArray.class]?decoded:[NSMutableArray new];
        NSString *sentence=self.analyzed[[self.selectedItem[@"line"] unsignedIntegerValue]][@"text"] ?: @"";
        [phrases addObject:@{@"word":self.selectedItem[@"token"][@"surface"] ?: @"",@"text":sentence,@"title":[NSUserDefaults.standardUserDefaults stringForKey:@"nw.open.current-game"] ?: @"PS2",@"date":@([NSDate date].timeIntervalSince1970)}];
        NSError *error=nil;[[NSJSONSerialization dataWithJSONObject:phrases options:NSJSONWritingPrettyPrinted error:&error] writeToURL:url options:NSDataWritingAtomic error:&error];self.saved=error==nil;if(error)self.lookupMessage=error.localizedDescription;[self updateDetails];return;
    }
    if([action isEqualToString:@"lesson"]){
        NSDictionary *lesson=data[@"lesson"];NSString *kind=lesson[@"kind"],*identifier=lesson[@"id"] ?: @"";
        NSString *group=[kind isEqual:@"particle"]?@"particles":[kind isEqual:@"usage"]?@"usage":[kind isEqual:@"subordinate"]?@"subordinates":@"";
        [self openPath:[NSString stringWithFormat:@"/grammar/%@%@%@",group,group.length?@"/":@"",identifier] text:nil];return;
    }
    if([action isEqualToString:@"kanji"]){[self openPath:@"/dictionary" text:data[@"character"]];return;}
    if([action isEqualToString:@"analysis"]){[self openPath:@"/dictionary" text:self.analyzed[[self.selectedItem[@"line"] unsignedIntegerValue]][@"text"]];return;}
}
- (void)openPath:(NSString *)path text:(NSString *)text{
    NSURLComponents *url=[NSURLComponents componentsWithString:[@"https://www.nihongowayfinder.com" stringByAppendingString:path]];
    if(text.length)url.queryItems=@[[NSURLQueryItem queryItemWithName:@"text" value:text],[NSURLQueryItem queryItemWithName:@"word" value:self.query ?: text]];
    if(url.URL)[self presentViewController:[[SFSafariViewController alloc] initWithURL:url.URL] animated:YES completion:nil];
}

- (void)openWayfinder{
    NSURLComponents *url=[NSURLComponents componentsWithString:@"https://www.nihongowayfinder.com/dictionary"];
    url.queryItems=@[[NSURLQueryItem queryItemWithName:@"word" value:self.query ?: @""]];
    [self presentViewController:[[SFSafariViewController alloc] initWithURL:url.URL] animated:YES completion:nil];
}
- (void)dictionaryLicense{[self presentViewController:[[SFSafariViewController alloc] initWithURL:[NSURL URLWithString:@"https://www.edrdg.org/edrdg/licence.html"]] animated:YES completion:nil];}
- (void)finishStudy{
    if(self.finished)return;self.finished=YES;self.revision++;self.analysisRevision++;
    [self.networkTask cancel];self.networkTask=nil;
    void (^resume)(void)=self.resume;self.resume=nil;if(resume)resume();
}
- (void)closeStudy{[self finishStudy];[self dismissViewControllerAnimated:YES completion:nil];}
- (void)viewDidDisappear:(BOOL)animated{[super viewDidDisappear:animated];if(self.isBeingDismissed || !self.presentingViewController)[self finishStudy];}
@end
void NWOpenStudyPresent(UIViewController *host,UIImage *image,void (^resume)(void)){
    Class bridge=NSClassFromString(@"ShellStudyBridge");
    SEL present=NSSelectorFromString(@"presentFrom:image:resume:");
    if(bridge && [bridge respondsToSelector:present]){
        ((void(*)(id,SEL,UIViewController*,UIImage*,void(^)(void)))objc_msgSend)(bridge,present,host,image,resume?:^{});
        return;
    }
    NWOpenStudyController *controller=[NWOpenStudyController new];controller.snapshot=image;controller.resume=resume;controller.modalPresentationStyle=UIModalPresentationFullScreen;
    [host presentViewController:controller animated:NO completion:nil];
}
void NWOpenStudyPreview(UIViewController *host){
    UIGraphicsImageRenderer *renderer=[[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(480,272)];
    UIImage *image=[renderer imageWithActions:^(UIGraphicsImageRendererContext *context){
        [[UIColor colorWithRed:0.12 green:0.10 blue:0.19 alpha:1] setFill];UIRectFill(CGRectMake(0,0,480,272));
        [@"今日は日本語を勉強します。" drawAtPoint:CGPointMake(30,115) withAttributes:@{NSFontAttributeName:[UIFont systemFontOfSize:28],NSForegroundColorAttributeName:UIColor.whiteColor}];
        [@"HP 123 △ SAVE ▲" drawAtPoint:CGPointMake(30,38) withAttributes:@{NSFontAttributeName:[UIFont systemFontOfSize:25],NSForegroundColorAttributeName:UIColor.whiteColor}];
        [@"LV99  □  XP 450" drawAtPoint:CGPointMake(30,208) withAttributes:@{NSFontAttributeName:[UIFont systemFontOfSize:22],NSForegroundColorAttributeName:UIColor.whiteColor}];
    }];
    NWOpenStudyPresent(host,image,^{});
}
