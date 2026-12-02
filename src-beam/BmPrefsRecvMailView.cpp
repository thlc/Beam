/*
 * Copyright 2002-2006, project beam (http://sourceforge.net/projects/beam).
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 *
 * Authors:
 *		Oliver Tappe <beam@hirschkaefer.de>
 */
#include <algorithm>

#include <Alert.h>
#include <FilePanel.h>
#include <MenuItem.h>
#include <PopUpMenu.h>

#include <HGroup.h>
#include <LayeredGroup.h>
#include <MPopup.h>
#include <MStringView.h>
#include <Space.h>
#include <VGroup.h>

#include "BetterButton.h"
#include "BubbleHelper.h"
#include "CLVEasyItem.h"
#include "Colors.h"
#include "ColumnListView.h"

#include "BmCheckControl.h"
#include "BmFilterChain.h"
#include "BmGuiUtil.h"
#include "BmIdentity.h"
#include "BmImapBridge.h"
#include "BmImapClient.h"
#include "BmImapAccount.h"
#include "BmLogHandler.h"
#include "BmMail.h"
#include "BmMailFolderList.h"
#include "BmMenuControl.h"
#include "BmMenuController.h"
#include "BmNetEndpointRoster.h"
#include "BmPrefs.h"
#include "BmPrefsRecvMailView.h"
#include "BmPrefsWin.h"
#include "BmRosterBase.h"
#include "BmSignature.h"
#include "BmSmtpAccount.h"
#include "BmTextControl.h"
#include "BmUtil.h"

/********************************************************************************\
	BmRecvAccItem
\********************************************************************************/

enum Columns {
	COL_KEY = 0,
	COL_TYPE,
	COL_CHECK,
	COL_DELETE,
	COL_FILTER_CHAIN,
	COL_SERVER,
	COL_PORT,
	COL_CHECK_INTERVAL,
	COL_ENCRYPTION_TYPE,
	COL_AUTH_METHOD,
	COL_USER,
	COL_PWD
};

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmRecvAccItem::BmRecvAccItem(ColumnListView* lv, BmListModelItem* _item)
	: inherited(lv, _item, false)
{
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmRecvAccItem::~BmRecvAccItem() {}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmRecvAccItem::UpdateView(BmUpdFlags flags, bool redraw, uint32 updColBitmap)
{
	BmRecvAccount* acc = ModelItem();
	if (flags & UPD_ALL) {
		const char* cols[] = {acc->Key().String(), acc->Type(), acc->CheckMail() ? "*" : "",
			acc->DeleteMailFromServer() ? "*" : "", acc->FilterChain().String(),
			acc->Server().String(), acc->PortNrString().String(),
			acc->CheckIntervalString().String(), acc->EncryptionType().String(),
			acc->AuthMethod().String(), acc->Username().String(),
			acc->PwdStoredOnDisk() ? "*****" : "", NULL};
		SetTextCols(0, cols);
		updColBitmap = 0xFFFFFFFF;
	}
	inherited::UpdateView(flags, redraw, updColBitmap);
}


/********************************************************************************\
	BmRecvAccView
\********************************************************************************/

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmRecvAccView::BmRecvAccView(int32 width, int32 height)
	: inherited(BRect(0, 0, float(width - 1), float(height - 1)), "Beam_RecvAccView",
		  B_SINGLE_SELECTION_LIST, false, true)
{
	int32 flags = CLV_SORT_KEYABLE;
	SetViewColor(B_TRANSPARENT_COLOR);
	if (ThePrefs->GetBool("StripedListView"))
		SetStripedBackground(true);
	else
		flags |= CLV_TELL_ITEMS_WIDTH;

	AddColumn(new CLVColumn("Account", 80.0, flags, 50.0));
	AddColumn(new CLVColumn("Type", 50.0, flags, 40.0));
	AddColumn(new CLVColumn("C", 20.0, flags, 20.0, "(C)heck?"));
	AddColumn(new CLVColumn("R", 20.0, flags, 20.0, "(R)emove mails from server?"));
	AddColumn(new CLVColumn("Filter chain", 80.0, flags, 40.0));
	AddColumn(new CLVColumn("Server", 80.0, flags, 40.0));
	AddColumn(new CLVColumn("Port", 40.0, 0, 40.0));
	AddColumn(new CLVColumn("Interval", 40.0, 0, 40.0));
	AddColumn(new CLVColumn("Encryption", 80.0, flags, 40.0));
	AddColumn(new CLVColumn("Auth method", 80.0, flags, 40.0));
	AddColumn(new CLVColumn("User", 80.0, flags, 40.0));
	AddColumn(new CLVColumn("Pwd", 50.0, flags, 40.0));

	SetSortFunction(CLVEasyItem::CompareItems);
	SetSortKey(COL_KEY);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmRecvAccView::~BmRecvAccView() {}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmListViewItem*
BmRecvAccView::CreateListViewItem(BmListModelItem* item, BMessage*)
{
	return new BmRecvAccItem(this, item);
}

/*------------------------------------------------------------------------------*\
	MessageReceived( msg)
		-
\*------------------------------------------------------------------------------*/
BmListViewItem*
BmRecvAccView::AddModelItem(BmListModelItem* item)
{
	BmListViewItem* viewItem = inherited::AddModelItem(item);
	if (viewItem) {
		Select(IndexOf(viewItem));
		ScrollToSelection();
	}
	return viewItem;
}

/*------------------------------------------------------------------------------*\
	MessageReceived( msg)
		-
\*------------------------------------------------------------------------------*/
void
BmRecvAccView::MessageReceived(BMessage* msg)
{
	try {
		switch (msg->what) {
			default:
				inherited::MessageReceived(msg);
		}
	} catch (BM_error& err) {
		// a problem occurred, we tell the user:
		BM_SHOWERR(BmString("RecvAccView:\n\t") << err.what());
	}
}


/********************************************************************************\
	BmPrefsRecvMailView
\********************************************************************************/

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
static const char* const MSG_SERVER_FOLDER_INDEX = "bm:index";
static const char* const MSG_SERVER_FOLDER_WIRE = "bm:wire";

BmPrefsRecvMailView::BmPrefsRecvMailView()
	: inherited("Receiving mail accounts (IMAP)"),
	  mClientCertPanel(NULL)
{
	MView* view = new VGroup(
		new BetterScrollView(minimax(-1, 100, 1E5, 1E5), mAccListView = new BmRecvAccView(400, 100),
			BM_SV_H_SCROLLBAR | BM_SV_V_SCROLLBAR | BM_SV_CORNER | BM_SV_CAPTION, "99 accounts"),
		new HGroup(mAddImapButton
			= new BetterButton("Add IMAP account", new BMessage(BM_ADD_IMAP_ACCOUNT), this),
			mRemoveButton
			= new BetterButton("Remove account", new BMessage(BM_REMOVE_ACCOUNT), this),
			0),
		new Space(minimax(0, 10, 0, 10)),
		new HGroup(
			new VGroup(
				new MBorder(M_LABELED_BORDER, 10, (char*)"Account info",
					new VGroup(mAccountControl = new BmTextControl("Account name:", false, 0, 25),
						new Space(minimax(0, 5, 0, 5)),
						new HGroup(mServerControl = new BmTextControl("Server / Port:"),
							mPortControl = new BmTextControl("", false, 0, 8), 0),
						new HGroup(
							mAuthControl = new BmMenuControl("Auth method:", new BPopUpMenu("")),
							mCheckAndSuggestButton = new BetterButton("Check and suggest",
								new BMessage(BM_CHECK_AND_SUGGEST), this, minimax(-1, -1, -1, -1)),
							0),
						new HGroup(mLoginControl = new BmTextControl("User / Pwd:"),
							mPwdControl = new BmTextControl("", false, 0, 8), 0),
						new Space(minimax(0, 5, 0, 5)),
						mHomeFolderControl = new BmMenuControl("Home folder:",
							new BmMenuController("", this, new BMessage(BM_HOME_FOLDER_SELECTED),
								&BmGuiRosterBase::RebuildFolderMenu, BM_MC_SKIP_FIRST_LEVEL)),
						mFilterChainControl = new BmMenuControl("Filter chain:",
							new BmMenuController("", this, new BMessage(BM_FILTER_CHAIN_SELECTED),
								&BmGuiRosterBase::RebuildFilterChainMenu,
								BM_MC_ADD_NONE_ITEM | BM_MC_LABEL_FROM_MARKED)),
						0)),
				new MBorder(M_LABELED_BORDER, 10, (char*)"Encryption & security",
					new VGroup(
						mEncryptionControl = new BmMenuControl("Encryption:", new BPopUpMenu("")),
						new HGroup(mAcceptedCertControl = new BmTextControl("Server certificate:"),
							mClearAcceptedCertButton
							= new BetterButton("Clear", new BMessage(BM_CLEAR_ACCEPTED_CERT), this),
							0),
						new HGroup(mClientCertControl = new BmTextControl("Client certificate:"),
							mSelectClientCertButton = new BetterButton("Select" B_UTF8_ELLIPSIS,
								new BMessage(BM_CLIENT_CERT_SELECTED), this),
							0),
						0)),
				0),
			new VGroup(
				new MBorder(M_LABELED_BORDER, 10, (char*)"Options",
					new VGroup(mAutoCheckIfPppUpControl = new BmCheckControl(
								   "Automatically check for mails only if PPP is up",
								   new BMessage(BM_CHECK_IF_PPP_UP_CHANGED), this,
								   ThePrefs->GetBool("AutoCheckOnlyIfPPPRunning")),
						new Space(minimax(0, 10, 0, 10)),
						mCheckAccountControl = new BmCheckControl(
							"Include in manual check", new BMessage(BM_CHECK_MAIL_CHANGED), this),
						new HGroup(
							mCheckEveryControl = new BmCheckControl("Check automatically every",
								new BMessage(BM_CHECK_EVERY_CHANGED), this),
							mCheckIntervalControl = new BmTextControl("", false, 4),
							mMinutesLabel = new MStringView("minutes"), new Space(), 0),
						mUseIdleControl = new BmCheckControl("Push new mail immediately (IDLE)",
							new BMessage(BM_USE_IDLE_CHANGED), this),
						new Space(minimax(0, 10, 0, 10)),
						mStorePwdControl = new BmCheckControl("Store password on disk (UNSAFE!)",
							new BMessage(BM_PWD_STORED_CHANGED), this),
						0)),
				new MBorder(M_LABELED_BORDER, 10, (char*)"Server folders",
					new VGroup(
						mServerFolderControls[0] = new BmMenuControl("Trash:", new BPopUpMenu("")),
						mServerFolderControls[1] = new BmMenuControl("Drafts:", new BPopUpMenu("")),
						mServerFolderControls[2] = new BmMenuControl("Sent:", new BPopUpMenu("")),
						mServerFolderControls[3] = new BmMenuControl("Spam:", new BPopUpMenu("")),
						0)),
				new Space(), 0),
			0),
		0);
	mGroupView->AddChild(dynamic_cast<BView*>(view));

	mPwdControl->TextView()->HideTyping(true);

	BmDividable::DivideSame(mAccountControl, mLoginControl, mClientCertControl, mServerControl,
		mEncryptionControl, mAuthControl, mHomeFolderControl, mFilterChainControl,
		mAcceptedCertControl, NULL);

	BmDividable::DivideSame(mServerFolderControls[0], mServerFolderControls[1],
		mServerFolderControls[2], mServerFolderControls[3], NULL);

	mPortControl->SetDivider(15);
	mPortControl->ct_mpm.weight = 0.4f;
	mPwdControl->SetDivider(15);
	mPwdControl->ct_mpm.weight = 0.4f;
	mSelectClientCertButton->ct_mpm = minimax(-1, -1, -1, -1, 0);
	mClearAcceptedCertButton->ct_mpm = minimax(-1, -1, -1, -1, 0);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
BmPrefsRecvMailView::~BmPrefsRecvMailView()
{
	delete mClientCertPanel;
	TheBubbleHelper->SetHelp(mAccListView, NULL);
	TheBubbleHelper->SetHelp(mAccountControl, NULL);
	TheBubbleHelper->SetHelp(mLoginControl, NULL);
	TheBubbleHelper->SetHelp(mPwdControl, NULL);
	TheBubbleHelper->SetHelp(mServerControl, NULL);
	TheBubbleHelper->SetHelp(mPortControl, NULL);
	TheBubbleHelper->SetHelp(mCheckAccountControl, NULL);
	TheBubbleHelper->SetHelp(mCheckEveryControl, NULL);
	TheBubbleHelper->SetHelp(mCheckIntervalControl, NULL);
	TheBubbleHelper->SetHelp(mUseIdleControl, NULL);
	TheBubbleHelper->SetHelp(mStorePwdControl, NULL);
	TheBubbleHelper->SetHelp(mEncryptionControl, NULL);
	TheBubbleHelper->SetHelp(mAuthControl, NULL);
	TheBubbleHelper->SetHelp(mHomeFolderControl, NULL);
	TheBubbleHelper->SetHelp(mFilterChainControl, NULL);
	TheBubbleHelper->SetHelp(mCheckAndSuggestButton, NULL);
	TheBubbleHelper->SetHelp(mAutoCheckIfPppUpControl, NULL);
	TheBubbleHelper->SetHelp(mClientCertControl, NULL);
	TheBubbleHelper->SetHelp(mSelectClientCertButton, NULL);
	TheBubbleHelper->SetHelp(mAcceptedCertControl, NULL);
	TheBubbleHelper->SetHelp(mClearAcceptedCertButton, NULL);
	for (int i = 0; i < SERVER_FOLDER_COUNT; ++i)
		TheBubbleHelper->SetHelp(mServerFolderControls[i], NULL);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::Initialize()
{
	inherited::Initialize();

	TheBubbleHelper->SetHelp(
		mAccListView, "This list view shows every receiving account you have defined.");
	TheBubbleHelper->SetHelp(mAccountControl,
		"Here you can enter a name for this account.\n"
		"This name is used to identify this account in Beamap.");
	TheBubbleHelper->SetHelp(mLoginControl,
		"Here you can enter the username which \n"
		"will be used during authentication.");
	TheBubbleHelper->SetHelp(mPwdControl,
		"Here you can enter the password which \n"
		"will be used during authentication.\n"
		"(You can only edit this field if you\n"
		"checked 'Store password on disk').");
	TheBubbleHelper->SetHelp(
		mClientCertControl, TheNetEndpointRoster->SupportsEncryption()
								? "Some servers require the user to authenticate\n"
								  "with a PKCS#12-client-certificate (as part of the SSL/TLS-\n"
								  "handshake). Here you can specify the file that contains\n"
								  "the client certificate."
								: "Certificate support is not available,\n"
								  "no addon could be loaded");
	TheBubbleHelper->SetHelp(
		mSelectClientCertButton, TheNetEndpointRoster->SupportsEncryption()
									 ? "Pressing this button allows you to select the\n"
									   "PKCS#12-file that is going to be used as the client\n"
									   "certificate in order to authenticate to the server."
									 : "Certificate support is not available,\n"
									   "no addon could be loaded");
	TheBubbleHelper->SetHelp(mServerControl,
		"Please enter the full name of the server \n"
		"into this field (e.g. 'imap.example.org').");
	TheBubbleHelper->SetHelp(mPortControl,
		"Please enter the port of the server \n"
		"into this field (usually 143, or 993 for TLS).");
	TheBubbleHelper->SetHelp(mCheckAccountControl,
		"Check this if you want to check this account \n"
		"when pressing the 'Check' button.");
	TheBubbleHelper->SetHelp(mCheckEveryControl,
		"Check this if you want to check this account \n"
		"in regular intervals.");
	TheBubbleHelper->SetHelp(mCheckIntervalControl,
		"Here you can enter the interval (in minutes)\n"
		"between automatic checks.");
	TheBubbleHelper->SetHelp(mUseIdleControl,
		"Keeps a connection to the server open, so that new mail\n"
		"shows up as soon as it arrives (IMAP IDLE).\n"
		"Otherwise the inbox is checked every minute.");
	TheBubbleHelper->SetHelp(mStorePwdControl,
		"Checking this allows Beamap to store the given \n"
		"password unsafely on disk.\n"
		"If you uncheck this, Beamap will ask you for the password\n"
		"everytime you use this account.");
	static BmString encrHelp;
	if (TheNetEndpointRoster->SupportsEncryption()) {
		encrHelp
			= "Here you can select the type of encryption to use:\n"
			  "<none>	- no encryption.";
		if (TheNetEndpointRoster->SupportsEncryptionType(BmRecvAccount::ENCR_TLS))
			encrHelp << "\n"
					 << "<auto>		- means the STARTTLS method will be used if available.\n"
						"STARTTLS	- TLS (Transport Layer Security) encryption on\n"
						"		  the standard port (usually 143).\n"
						"TLS		- TLS (Transport Layer Security) encryption on\n"
						"		  a special port (usually 993).";
		if (TheNetEndpointRoster->SupportsEncryptionType(BmRecvAccount::ENCR_SSL))
			encrHelp << "\n"
					 << "SSL		- SSL (Secure Socket Layer) encryption on\n"
						"		  a special port (usually 993).";
	} else {
		encrHelp
			= "Encryption is not available,\n"
			  "no addon could be loaded";
	}
	TheBubbleHelper->SetHelp(mEncryptionControl, encrHelp.String());
	TheBubbleHelper->SetHelp(mAuthControl,
		"Here you can select the authentication type to use:\n"
		"<auto>		- means the best (safest) available mode is used automatically.\n"
		"DIGEST-MD5	- is safe, neither password nor user are sent in cleartext.\n"
		"CRAM-MD5		- is safe, neither password nor user are sent in cleartext.\n"
		"PLAIN		- is unsafe (unless encrypted), password is sent in cleartext.\n"
		"LOGIN		- is unsafe (unless encrypted), password is sent in cleartext.");
	TheBubbleHelper->SetHelp(mHomeFolderControl,
		"Here you can select the mail folder where all mails \n"
		"received through this account shall be filed into by default.\n"
		"N.B.: Mail filters will overrule this setting.");
	TheBubbleHelper->SetHelp(mFilterChainControl,
		"Here you can select the filter chain to be used \n"
		"for every mail received through this account.");
	for (int i = 0; i < SERVER_FOLDER_COUNT; ++i) {
		TheBubbleHelper->SetHelp(mServerFolderControls[i],
			"The folder on the server that Beamap uses for this purpose.\n"
			"'Automatic' uses the folder the server marks for it,\n"
			"or else the one with the usual name.\n"
			"The list is known once the account has connected.");
	}
	TheBubbleHelper->SetHelp(mCheckAndSuggestButton,
		"When you click here, Beamap will connect to the server,\n"
		"check which authentication types it supports and select\n"
		"the most secure.");
	TheBubbleHelper->SetHelp(mAutoCheckIfPppUpControl,
		"If you check this, automatic checks take place only if you\n"
		"have a running dialup-connection.\n"
		"If you have a permanent connection to the internet, you MUST\n"
		"uncheck this, otherwise no automatic checks will happen!\n"
		"Please note that this setting is valid for all accounts, not\n"
		"just for this one!");
	TheBubbleHelper->SetHelp(mAcceptedCertControl,
		"This shows the MD5-fingerprint of the server certificate\n"
		"which has been permanently accepted in one of the preceeding\n"
		"sessions.");
	TheBubbleHelper->SetHelp(mClearAcceptedCertButton,
		"Pressing this button resets the certificate information for\n"
		"this account, such that Beamap no longer accepts the server's\n"
		"certificate automatically.");

	mAccountControl->SetTarget(this);
	mLoginControl->SetTarget(this);
	mPortControl->SetTarget(this);
	mPwdControl->SetTarget(this);
	mServerControl->SetTarget(this);
	mCheckAccountControl->SetTarget(this);
	mCheckEveryControl->SetTarget(this);
	mCheckIntervalControl->SetTarget(this);
	mUseIdleControl->SetTarget(this);
	mStorePwdControl->SetTarget(this);

	AddItemToMenu(mEncryptionControl->Menu(),
		new BMenuItem(BM_NoItemLabel.String(), new BMessage(BM_ENCRYPTION_SELECTED)), this);
	if (TheNetEndpointRoster->SupportsEncryptionType(BmRecvAccount::ENCR_TLS)) {
		AddItemToMenu(mEncryptionControl->Menu(),
			new BMenuItem(BmRecvAccount::ENCR_AUTO, new BMessage(BM_ENCRYPTION_SELECTED)), this);
		AddItemToMenu(mEncryptionControl->Menu(),
			new BMenuItem(BmRecvAccount::ENCR_STARTTLS, new BMessage(BM_ENCRYPTION_SELECTED)),
			this);
		AddItemToMenu(mEncryptionControl->Menu(),
			new BMenuItem(BmRecvAccount::ENCR_TLS, new BMessage(BM_ENCRYPTION_SELECTED)), this);
	}
	if (TheNetEndpointRoster->SupportsEncryptionType(BmRecvAccount::ENCR_SSL)) {
		AddItemToMenu(mEncryptionControl->Menu(),
			new BMenuItem(BmRecvAccount::ENCR_SSL, new BMessage(BM_ENCRYPTION_SELECTED)), this);
	}

	mAccListView->SetSelectionMessage(new BMessage(BM_SELECTION_CHANGED));
	mAccListView->SetTarget(this);
	mAccListView->StartJob(TheRecvAccountList.Get(), false);
	ShowAccount(-1);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::Activated()
{
	inherited::Activated();
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::WriteStateInfo()
{
	mAccListView->WriteStateInfo();
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
bool
BmPrefsRecvMailView::SanityCheck()
{
	return DoSanityCheck(TheRecvAccountList.Get(), Name());
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::SaveData()
{
	TheRecvAccountList->Store();
	TheMailFolderList->UpdateCountExclusionsAsync();
	if (TheImapBridge)
		TheImapBridge->AccountsChanged();
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::UndoChanges()
{
	TheRecvAccountList->ResetToSaved();
	ShowAccount(-1);
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::EncryptionSelected()
{
	if (!mCurrAcc)
		return;
	BMenuItem* item = mEncryptionControl->Menu()->FindMarked();
	BmString encryptionType;
	if (item && BM_NoItemLabel != item->Label()) {
		encryptionType = item->Label();
		mCurrAcc->EncryptionType(encryptionType);
	} else {
		mCurrAcc->EncryptionType("");
	}
	BmString currPort = mPortControl->Text();
	if (encryptionType == BmRecvAccount::ENCR_TLS || encryptionType == BmRecvAccount::ENCR_SSL) {
		if (currPort == mCurrAcc->DefaultPort(false))
			// auto-switch to encrypted default-port:
			mPortControl->SetText(mCurrAcc->DefaultPort(true));
	} else {
		if (currPort == mCurrAcc->DefaultPort(true))
			// auto-switch to unencrypted default-port:
			mPortControl->SetText(mCurrAcc->DefaultPort(false));
	}
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::AuthTypeSelected()
{
	if (!mCurrAcc)
		return;
	BMenuItem* item = mAuthControl->Menu()->FindMarked();
	if (item)
		mCurrAcc->AuthMethod(item->Label());
	else
		mCurrAcc->AuthMethod("");
}

/*------------------------------------------------------------------------------*\
	MessageReceived( msg)
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::MessageReceived(BMessage* msg)
{
	try {
		switch (msg->what) {
			case BM_SELECTION_CHANGED:
			{
				int32 index = mAccListView->CurrentSelection(0);
				ShowAccount(index);
				break;
			}
			case BM_TEXTFIELD_MODIFIED:
			{
				if (mCurrAcc) {
					BView* srcView = NULL;
					msg->FindPointer("source", (void**)&srcView);
					BmTextControl* source = dynamic_cast<BmTextControl*>(srcView);
					if (source == mAccountControl) {
						BmString oldName = mCurrAcc->Name();
						BmString newName = mAccountControl->Text();
						TheRecvAccountList->RenameItem(oldName, newName);
						BmRef<BmIdentity> correspIdent;
						BmModelItemMap::const_iterator iter;
						// update any links to this account:
						BAutolock lock(TheIdentityList->ModelLocker());
						for (iter = TheIdentityList->begin(); iter != TheIdentityList->end();
							++iter) {
							BmIdentity* ident = dynamic_cast<BmIdentity*>(iter->second.Get());
							if (ident) {
								// rename link to this account
								if (ident->RecvAccount() == oldName)
									ident->RecvAccount(newName);
								// take note that we have an identity that shares the
								// name with this account:
								if (ident->Key() == oldName)
									correspIdent = ident;
							}
						}
						// rename identity that shares the name with this account:
						if (correspIdent)
							TheIdentityList->RenameItem(oldName, newName);
					} else if (source == mLoginControl)
						mCurrAcc->Username(mLoginControl->Text());
					else if (source == mPortControl)
						mCurrAcc->PortNr(uint16(atoi(mPortControl->Text())));
					else if (source == mPwdControl)
						mCurrAcc->Password(mPwdControl->Text());
					else if (source == mServerControl)
						mCurrAcc->Server(mServerControl->Text());
					else if (source == mCheckIntervalControl)
						mCurrAcc->CheckInterval(int16(MAX(0, atoi(mCheckIntervalControl->Text()))));
					else if (source == mClientCertControl)
						mCurrAcc->ClientCertificate(mClientCertControl->Text());
					NoticeChange();
				}
				break;
			}
			case BM_CHECK_MAIL_CHANGED:
			{
				if (mCurrAcc) {
					mCurrAcc->CheckMail(mCheckAccountControl->Value());
					NoticeChange();
				}
				break;
			}
			case BM_CHECK_EVERY_CHANGED:
			{
				bool val = mCheckEveryControl->Value();
				mCheckIntervalControl->SetEnabled(val);
				if (!val) {
					mCheckIntervalControl->SetTextSilently("");
					if (mCurrAcc)
						mCurrAcc->CheckInterval(0);
				}
				mMinutesLabel->SetHighColor(tint_color(
					ui_color(B_PANEL_TEXT_COLOR), val ? B_NO_TINT : B_DISABLED_MARK_TINT));
				mMinutesLabel->Invalidate();
				NoticeChange();
				break;
			}
			case BM_SERVER_FOLDER_SELECTED:
			{
				BmImapAccount* imapAcc = dynamic_cast<BmImapAccount*>(mCurrAcc.Get());
				int32 index;
				const char* wireName;
				if (imapAcc && msg->FindInt32(MSG_SERVER_FOLDER_INDEX, &index) == B_OK
					&& msg->FindString(MSG_SERVER_FOLDER_WIRE, &wireName) == B_OK
					&& index >= 0 && index < SERVER_FOLDER_COUNT) {
					imapAcc->ServerFolder(BmImapAccount::nServerFolderUses[index], wireName);
					NoticeChange();
				}
				break;
			}
			case BM_USE_IDLE_CHANGED:
			{
				BmImapAccount* imapAcc = dynamic_cast<BmImapAccount*>(mCurrAcc.Get());
				if (imapAcc) {
					imapAcc->UseIdle(mUseIdleControl->Value());
					NoticeChange();
				}
				break;
			}
			case BM_PWD_STORED_CHANGED:
			{
				bool val = mStorePwdControl->Value();
				mPwdControl->SetEnabled(val);
				if (!val)
					mPwdControl->SetText("");
				if (mCurrAcc)
					mCurrAcc->PwdStoredOnDisk(val);
				NoticeChange();
				break;
			}
			case BM_CHECK_IF_PPP_UP_CHANGED:
			{
				ThePrefs->SetBool("AutoCheckOnlyIfPPPRunning", mAutoCheckIfPppUpControl->Value());
				NoticeChange();
				break;
			}
			case BM_ENCRYPTION_SELECTED:
			{
				EncryptionSelected();
				NoticeChange();
				break;
			}
			case BM_AUTH_SELECTED:
			{
				AuthTypeSelected();
				NoticeChange();
				break;
			}
			case BM_HOME_FOLDER_SELECTED:
			{
				BMenuItem* item = NULL;
				void* ptr;
				if (msg->FindPointer("source", &ptr) == B_OK)
					item = static_cast<BMenuItem*>(ptr);
				mHomeFolderControl->ClearMark();
				if (item) {
					BMenuItem* currItem = item;
					BMenu* currMenu = item->Menu();
					BmString path;
					while (currMenu && currItem && currItem != mHomeFolderControl->MenuItem()) {
						if (!path.Length())
							path.Prepend(BmString(currItem->Label()));
						else
							path.Prepend(BmString(currItem->Label()) << "/");
						currItem = currMenu->Superitem();
						currMenu = currMenu->Supermenu();
					}
					mCurrAcc->HomeFolder(path);
					mHomeFolderControl->MarkItem(path.String());
				} else {
					mCurrAcc->HomeFolder(BmMailFolder::IN_FOLDER_NAME);
					mHomeFolderControl->MarkItem(BmMailFolder::IN_FOLDER_NAME);
				}
				NoticeChange();
				break;
			}
			case BM_FILTER_CHAIN_SELECTED:
			{
				BMenuItem* item = mFilterChainControl->Menu()->FindMarked();
				if (item && BM_NoItemLabel != item->Label())
					mCurrAcc->FilterChain(item->Label());
				else
					mCurrAcc->FilterChain("");
				NoticeChange();
				break;
			}
			case BM_CHECK_AND_SUGGEST:
			{
				if (mCurrAcc) {
					// ToDo: this should be made asynchronous (using messages):
					BmString suggestedAuthType;
					BmString encryptionType;
					BmImapAccount* imapAcc = dynamic_cast<BmImapAccount*>(mCurrAcc.Get());
					if (imapAcc) {
						try {
							BmImapClient client(imapAcc, BmString("IMAP_") << imapAcc->Key());
							BmImapClient::ProbeResult probe = client.Probe();
							suggestedAuthType = probe.suggestedAuth;
							encryptionType = probe.suggestedEncryption;
						} catch (imap::Error& e) {
							BmString text("Could not check the server:\n\n");
							text << e.what();
							ShowAlertWithType(text, B_WARNING_ALERT);
							break;
						}
					}
					if (suggestedAuthType.Length())
						mAuthControl->MarkItem(suggestedAuthType.String());
					else
						mAuthControl->MarkItem(BM_NoItemLabel.String());
					AuthTypeSelected();
					if (encryptionType.Length())
						mEncryptionControl->MarkItem(encryptionType.String());
					else
						mEncryptionControl->MarkItem(BM_NoItemLabel.String());
					EncryptionSelected();
					NoticeChange();
				}
				break;
			}
			case BM_CLIENT_CERT_SELECTED:
			{
				entry_ref certRef;
				if (msg->FindRef("refs", 0, &certRef) != B_OK) {
					// first step, let user select new certificate:
					if (!mClientCertPanel) {
						BmString certPath = TheNetEndpointRoster->GetCertPath();
						entry_ref eref;
						status_t err = get_ref_for_path(certPath.String(), &eref);
						mClientCertPanel = new BFilePanel(B_OPEN_PANEL, new BMessenger(this),
							err == B_OK ? &eref : NULL, B_FILE_NODE, false, msg);
					}
					mClientCertPanel->Show();
				} else {
					// second step, set data accordingly:
					mCurrAcc->ClientCertificate(certRef.name);
					mClientCertControl->SetText(certRef.name);
					NoticeChange();
				}
				break;
			}
			case BM_CLEAR_ACCEPTED_CERT:
			{
				mCurrAcc->AcceptedCertID("");
				mAcceptedCertControl->SetText("");
				NoticeChange();
				break;
			}
			case BM_ADD_IMAP_ACCOUNT:
			{
				BmString key("new account");
				for (int32 i = 1; TheRecvAccountList->FindItemByKey(key); ++i) {
					key = BmString("new account_") << i;
				}
				BmRecvAccount* recvAcc = new BmImapAccount(key.String(), TheRecvAccountList.Get());
				TheRecvAccountList->AddItemToList(recvAcc);
				mAccountControl->MakeFocus(true);
				mAccountControl->TextView()->SelectAll();
				NoticeChange();
				// create an identity corresponding to this account:
				BmIdentity* newIdent = new BmIdentity(key.String(), TheIdentityList.Get());
				newIdent->RecvAccount(key);
				TheIdentityList->AddItemToList(newIdent);
				break;
			}
			case BM_REMOVE_ACCOUNT:
			{
				int32 buttonPressed;
				if (msg->FindInt32("which", &buttonPressed) != B_OK) {
					// first step, ask user about it:
					BAlert* alert = new BAlert("Remove mail account",
						(BmString("Are you sure about removing the account <")
							<< mCurrAcc->Name() << ">?")
							.String(),
						"Remove account and its identities", "Remove account, keep identities",
						"Cancel", B_WIDTH_AS_USUAL, B_WARNING_ALERT);
					alert->SetShortcut(2, B_ESCAPE);
					alert->Go(new BInvoker(new BMessage(BM_REMOVE_ACCOUNT), BMessenger(this)));
				} else {
					// second step, do it if user said ok:
					if (buttonPressed < 2) {
						if (buttonPressed == 0) {
							BmIdentityVect identities;
							TheIdentityList->FindIdentitiesForRecvAccount(
								mCurrAcc->Key(), identities);
							BmIdentityVect::iterator iter;
							for (iter = identities.begin(); iter != identities.end(); ++iter) {
								TheIdentityList->RemoveItemFromList(iter->Get());
							}
						}
						TheRecvAccountList->RemoveItemFromList(mCurrAcc.Get());
						mCurrAcc = NULL;
						NoticeChange();
					}
				}
				break;
			}
			case BM_COMPLAIN_ABOUT_FIELD:
			{
				int32 buttonPressed;
				if (msg->FindInt32("which", &buttonPressed) != B_OK) {
					BmString complaint;
					complaint = msg->FindString(MSG_COMPLAINT);
					// first step, tell user about complaint:
					BAlert* alert = new BAlert("Sanity check failed", complaint.String(), "OK",
						NULL, NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
					alert->SetShortcut(0, B_ESCAPE);
					alert->Go(new BInvoker(new BMessage(*msg), BMessenger(this)));
					BmRecvAccount* acc = NULL;
					msg->FindPointer(MSG_ITEM, (void**)&acc);
					BmListViewItem* accItem = mAccListView->FindViewItemFor(acc);
					if (accItem)
						mAccListView->Select(mAccListView->IndexOf(accItem));
				} else {
					// second step, set corresponding focus:
					BmString fieldName;
					fieldName = msg->FindString(MSG_FIELD_NAME);
					if (fieldName.ICompare("username") == 0)
						mLoginControl->MakeFocus(true);
					else if (fieldName.ICompare("recvserver") == 0)
						mServerControl->MakeFocus(true);
					else if (fieldName.ICompare("portnr") == 0)
						mPortControl->MakeFocus(true);
					else if (fieldName.ICompare("checkinterval") == 0)
						mCheckIntervalControl->MakeFocus(true);
					else if (fieldName.ICompare("pwdstoredondisk") == 0)
						mStorePwdControl->MakeFocus(true);
					else if (fieldName.ICompare("authmethod") == 0)
						mAuthControl->MakeFocus(true);
				}
				break;
			}
			default:
				inherited::MessageReceived(msg);
		}
	} catch (BM_error& err) {
		// a problem occurred, we tell the user:
		BM_SHOWERR(BmString("PrefsView_") << Name() << ":\n\t" << err.what());
	}
}

/*------------------------------------------------------------------------------*\
	()
		-
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::ShowAccount(int32 selection)
{
	bool enabled = (selection != -1);
	mAccountControl->SetEnabled(enabled);
	mLoginControl->SetEnabled(enabled);
	mPortControl->SetEnabled(enabled);
	mServerControl->SetEnabled(enabled);
	mAcceptedCertControl->SetEnabled(false);
	if (TheNetEndpointRoster->SupportsEncryption()) {
		mEncryptionControl->SetEnabled(enabled);
		mClientCertControl->SetEnabled(enabled);
		mSelectClientCertButton->SetEnabled(enabled);
		mClearAcceptedCertButton->SetEnabled(enabled);
	} else {
		mEncryptionControl->SetEnabled(false);
		mClientCertControl->SetEnabled(false);
		mSelectClientCertButton->SetEnabled(false);
		mClearAcceptedCertButton->SetEnabled(false);
	}
	mAuthControl->SetEnabled(enabled);
	mHomeFolderControl->SetEnabled(enabled);
	mFilterChainControl->SetEnabled(enabled);
	mRemoveButton->SetEnabled(enabled);
	mCheckAccountControl->SetEnabled(enabled);
	mAutoCheckIfPppUpControl->SetEnabled(enabled);
	mCheckEveryControl->SetEnabled(enabled);
	mCheckAndSuggestButton->SetEnabled(enabled);
	mUseIdleControl->SetEnabled(enabled);
	mStorePwdControl->SetEnabled(enabled);
	// IMAP accounts mirror their mailboxes, mails are not filed elsewhere
	mHomeFolderControl->SetEnabled(false);

	mAuthControl->MakeEmpty();

	if (selection == -1) {
		mCurrAcc = NULL;
		mAccountControl->SetTextSilently("");
		mLoginControl->SetTextSilently("");
		mPortControl->SetTextSilently("");
		mPwdControl->SetTextSilently("");
		mServerControl->SetTextSilently("");
		mCheckIntervalControl->SetTextSilently("");
		mEncryptionControl->ClearMark();
		mAuthControl->ClearMark();
		mHomeFolderControl->ClearMark();
		mFilterChainControl->ClearMark();
		mCheckAccountControl->SetValue(0);
		mAutoCheckIfPppUpControl->SetValue(0);
		mCheckEveryControl->SetValue(0);
		mUseIdleControl->SetValue(0);
		mStorePwdControl->SetValue(0);
		mPwdControl->SetEnabled(false);
		mCheckIntervalControl->SetEnabled(false);
		mMinutesLabel->SetHighColor(tint_color(ui_color(B_PANEL_TEXT_COLOR), B_DISABLED_MARK_TINT));
		mClientCertControl->SetTextSilently("");
		mAcceptedCertControl->SetTextSilently("");
	} else {
		BmRecvAccItem* accItem = dynamic_cast<BmRecvAccItem*>(mAccListView->ItemAt(selection));
		if (accItem) {
			if (mCurrAcc != accItem->ModelItem()) {
				mCurrAcc = accItem->ModelItem();
				if (mCurrAcc) {
					mAccountControl->SetTextSilently(mCurrAcc->Name().String());
					mLoginControl->SetTextSilently(mCurrAcc->Username().String());
					mPortControl->SetTextSilently(mCurrAcc->PortNrString().String());
					mPwdControl->SetTextSilently(mCurrAcc->Password().String());
					mServerControl->SetTextSilently(mCurrAcc->Server().String());
					mEncryptionControl->MarkItem((mCurrAcc->EncryptionType().Length()
													 && TheNetEndpointRoster->SupportsEncryption())
													 ? mCurrAcc->EncryptionType().String()
													 : BM_NoItemLabel.String());
					vector<BmString> authTypes;
					mCurrAcc->GetSupportedAuthTypes(authTypes);
					vector<BmString>::iterator authTypeIter = authTypes.begin();
					for (; authTypeIter != authTypes.end(); ++authTypeIter) {
						AddItemToMenu(mAuthControl->Menu(),
							new BMenuItem(authTypeIter->String(), new BMessage(BM_AUTH_SELECTED)),
							this);
					}
					mAuthControl->MarkItem(mCurrAcc->AuthMethod().String());
					mHomeFolderControl->MarkItem(mCurrAcc->HomeFolder().String());
					mFilterChainControl->MarkItem(mCurrAcc->FilterChain().Length()
													  ? mCurrAcc->FilterChain().String()
													  : BM_NoItemLabel.String());
					mCheckAccountControl->SetValue(mCurrAcc->CheckMail());
					mAutoCheckIfPppUpControl->SetValueSilently(
						ThePrefs->GetBool("AutoCheckOnlyIfPPPRunning"));
					mCheckEveryControl->SetValue(mCurrAcc->CheckInterval() > 0 ? 1 : 0);
					mCheckIntervalControl->SetTextSilently(
						mCurrAcc->CheckIntervalString().String());
					BmImapAccount* imapAcc = dynamic_cast<BmImapAccount*>(mCurrAcc.Get());
					mUseIdleControl->SetValue(imapAcc && imapAcc->UseIdle());
					mStorePwdControl->SetValue(mCurrAcc->PwdStoredOnDisk());
					mPwdControl->SetEnabled(mCurrAcc->PwdStoredOnDisk());
					mCheckIntervalControl->SetEnabled(mCurrAcc->CheckInterval() > 0);
					mMinutesLabel->SetHighColor(tint_color(ui_color(B_PANEL_TEXT_COLOR),
						mCurrAcc->CheckInterval() > 0 ? B_NO_TINT : B_DISABLED_MARK_TINT));
					mClientCertControl->SetTextSilently(mCurrAcc->ClientCertificate().String());
					mAcceptedCertControl->SetTextSilently(mCurrAcc->AcceptedCertID().String());
				}
			}
		} else
			mCurrAcc = NULL;
	}
	ShowServerFolders();
	mMinutesLabel->Invalidate();
}

/*------------------------------------------------------------------------------*	ShowServerFolders()
		-	fills the server folder menus from the account's last known
			mailbox list (empty until the account has connected once)
\*------------------------------------------------------------------------------*/
void
BmPrefsRecvMailView::ShowServerFolders()
{
	BmImapAccount* imapAcc = dynamic_cast<BmImapAccount*>(mCurrAcc.Get());
	std::vector<BmImapBridge::MailboxEntry> boxes;
	if (imapAcc && TheImapBridge) {
		// only mirrored mailboxes can be used, INBOX first
		std::vector<BmImapBridge::MailboxEntry> all = TheImapBridge->Mailboxes(imapAcc->Name());
		for (size_t b = 0; b < all.size(); ++b) {
			if (all[b].selectable && all[b].subscribed)
				boxes.push_back(all[b]);
		}
		std::sort(boxes.begin(), boxes.end(),
			[](const BmImapBridge::MailboxEntry& a, const BmImapBridge::MailboxEntry& b) {
				bool aInbox = a.wireName == "INBOX", bInbox = b.wireName == "INBOX";
				if (aInbox != bInbox)
					return aInbox;
				return a.name.ICompare(b.name) < 0;
			});
	}
	for (int i = 0; i < SERVER_FOLDER_COUNT; ++i) {
		BmMenuControl* control = mServerFolderControls[i];
		const char* use = BmImapAccount::nServerFolderUses[i];
		control->MakeEmpty();
		if (!imapAcc) {
			control->ClearMark();
			control->SetEnabled(false);
			continue;
		}
		BmString autoWire = TheImapBridge
								? TheImapBridge->AutoSpecialMailbox(imapAcc->Name(), use)
								: BmString();
		BmString autoLabel("Automatic");
		BmString chosen = imapAcc->ServerFolder(use);
		BmString markLabel;
		for (size_t b = 0; b < boxes.size(); ++b) {
			if (boxes[b].wireName == autoWire)
				autoLabel << " (" << boxes[b].name << ")";
		}
		if (autoWire.Length() == 0)
			autoLabel << " (none found)";
		BMessage* msg = new BMessage(BM_SERVER_FOLDER_SELECTED);
		msg->AddInt32(MSG_SERVER_FOLDER_INDEX, i);
		msg->AddString(MSG_SERVER_FOLDER_WIRE, "");
		AddItemToMenu(control->Menu(), new BMenuItem(autoLabel.String(), msg), this);
		markLabel = autoLabel;
		bool separated = false;
		for (size_t b = 0; b < boxes.size(); ++b) {
			if (!separated) {
				control->Menu()->AddSeparatorItem();
				separated = true;
			}
			msg = new BMessage(BM_SERVER_FOLDER_SELECTED);
			msg->AddInt32(MSG_SERVER_FOLDER_INDEX, i);
			msg->AddString(MSG_SERVER_FOLDER_WIRE, boxes[b].wireName.String());
			AddItemToMenu(control->Menu(), new BMenuItem(boxes[b].name.String(), msg), this);
			if (chosen.Length() && boxes[b].wireName == chosen)
				markLabel = boxes[b].name;
		}
		control->MarkItem(markLabel.String());
		control->SetEnabled(!boxes.empty());
	}
}
